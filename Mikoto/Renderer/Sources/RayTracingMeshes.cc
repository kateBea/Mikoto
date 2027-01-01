//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.


// The meshes of a world as rays see them. They are kept from frame to frame, because describing every actor again takes
// far longer than finding out which ones changed:
//
//   FindChangedMeshes     actors that said so, those of the last frame once more, and those that never say it
//   FollowMesh            which actors rays meet at all, and with what material
//   PackMeshMaterials     one record per material, all again when one of them changes
//   DescribeMesh          an actor's shape, place and material
//   SumUpMeshes           what tells whether the packed scene is still the same

#include <cstring>
#include <exception>

#include <EASTL/sort.h>

#include <Animation/AnimationWorld.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/Utility.hh>

#include <Core/Profiler.hh>

#include <Material/SurfaceMaterial.hh>

#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/RayTracing/RayTracing.hh>
#include <Renderer/VirtualGeometry/VirtualRayGeometry.hh>

#include <Scene/Components/DecalComponent.hh>
#include <Scene/Components/ScreenContent.hh>
#include <Scene/Wind.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace scene;

    static constexpr u32 kNoPlace{ ~0u };

    // The light that a mesh is the shape of: its own, or that of the nearest parent with one.
    static auto FindMeshAreaLight( const World &scene, entt::entity entity ) -> const AreaLight * {
        const auto &registry{ scene.GetRegistry() };

        while ( entity != entt::null ) {
            if ( const auto *component{ registry.try_get<LightComponent>( entity ) }; component && component->IsTypeActive( LightType::eAreaLight ) ) {
                const auto &light{ component->Get<AreaLight>() };
                const auto *tag{ registry.try_get<TagComponent>( entity ) };
                return tag && tag->IsActive() && light.GetShape() == AreaLightShape::eMesh ? &light : nullptr;
            }

            const auto *relation{ registry.try_get<RelationComponent>( entity ) };
            const auto *parent{ relation && relation->HasParent() ? scene.FindByID( *relation->GetParent() ) : nullptr };
            entity = parent ? parent->Get() : entt::null;
        }

        return nullptr;
    }

    // Rays only know surface materials.
    static auto GetTracedMaterial( const MaterialComponent &component ) -> material::SurfaceMaterial * {
        // Packing it may resolve its textures.
        auto material{ component.GetMaterialReference() };
        return component.HasMaterial() ? dynamic_cast<material::SurfaceMaterial *>( material.GetPtr() ) : nullptr;
    }

    // Which textures a material names, whether they are there yet or not.
    auto RayTracingModule::HashTextures( const material::SurfaceMaterial &source ) -> u64 {
        u64 hash{ kRevisionHashSeed };

        for ( usize index{}; index < material::kMapTypeCount; ++index ) {
            const auto type{ static_cast<material::MapType>( index ) };

            if ( !source.IsTextureUsed( type ) ) {
                continue;
            }

            Hash( hash, index );

            if ( const auto path{ source.GetTexturePath( type ) }; !path.IsEmpty() ) {
                HashBytes( hash, path.GetC_Str(), std::strlen( path.GetC_Str() ) );
            }
            else {
                Hash( hash, source.GetTexture( type ).GetPtr() );
            }
        }

        return hash;
    }

    // What a material's record says beside what its textures are at the moment.
    auto RayTracingModule::GetLastingRecord( const Material &record ) -> Material {
        auto lasting{ record };
        lasting.mTextures = Material{}.mTextures;
        lasting.mLinearMaps = 0;
        lasting.mFlags.y &= ~( kMaterialRoughnessInRedBit | kMaterialSpecularInRedBit );
        return lasting;
    }

    // Lights whose shape is a mesh change without a word to the meshes that they are the light of.
    auto RayTracingModule::HashMeshLights( const World &scene ) const -> u64 {
        u64 hash{};

        if ( !mConfiguration.mPathTracingEnabled ) {
            return hash;
        }

        for ( const auto [entity, tag, component]: scene.GetRegistry().view<TagComponent, LightComponent>().each() ) {
            if ( !component.IsTypeActive( LightType::eAreaLight ) || component.Get<AreaLight>().GetShape() != AreaLightShape::eMesh ) {
                continue;
            }

            const auto &light{ component.Get<AreaLight>() };
            Hash( hash, entity );
            Hash( hash, tag.IsActive() );
            Hash( hash, light.GetColor() );
            Hash( hash, GetShaderIntensity( light ) );
            Hash( hash, light.IsTwoSided() );
        }

        // Other actors may have become their children.
        if ( hash != 0 ) {
            Hash( hash, scene.GetHierarchyRevision() );
        }

        return hash;
    }

    auto RayTracingModule::FindMeshPlace( const entt::entity entity ) const -> u32 {
        const auto index{ entt::to_entity( entity ) };
        return index < mTracedMeshes.mPlaces.size() ? mTracedMeshes.mPlaces[index] : kNoPlace;
    }

    auto RayTracingModule::ForgetMesh( const u32 place ) -> void {
        auto &traced{ mTracedMeshes };
        const auto &entry{ traced.mEntries[place] };
        traced.mAreMaterialsStale |= entry.mIsScreen;

        if ( const auto found{ traced.mMaterials.find( entry.mMaterial ) }; found != traced.mMaterials.end() && --found->second.mUsers == 0 ) {
            traced.mMaterials.erase( found );
            traced.mAreMaterialsStale = true;
        }

        traced.mPlaces[entt::to_entity( entry.mEntity )] = kNoPlace;

        // The last one takes its place.
        if ( const auto last{ as<u32>( traced.mEntries.size() - 1 ) }; place != last ) {
            traced.mEntries[place] = eastl::move( traced.mEntries[last] );
            traced.mInstances[place] = eastl::move( traced.mInstances[last] );
            traced.mPlaces[entt::to_entity( traced.mEntries[place].mEntity )] = place;
        }

        traced.mEntries.pop_back();
        traced.mInstances.pop_back();
        traced.mIsReordered = true;
    }

    // Whether rays meet an actor's mesh, and with what material. What it is like is read once that is known for all.
    auto RayTracingModule::FollowMesh( const World &scene, const entt::entity entity ) -> void {
        auto &traced{ mTracedMeshes };
        const auto &registry{ scene.GetRegistry() };
        material::SurfaceMaterial *material{};

        if ( registry.valid( entity ) && registry.all_of<TagComponent, TransformComponent, MeshComponent, MaterialComponent>( entity ) ) {
            const auto &mesh{ registry.get<MeshComponent>( entity ) };

            // DBuffer mesh decals change only the raster DBuffer; traced, they would be a surface of their own.
            if ( registry.get<TagComponent>( entity ).IsActive() && mesh.HasMesh() && !mesh.IsReplaced() && mesh.GetDecalMeshMode() != MeshComponent::DecalMeshMode::eBuffer ) {
                material = GetTracedMaterial( registry.get<MaterialComponent>( entity ) );
            }
        }

        auto place{ FindMeshPlace( entity ) };

        // Another actor had this number before.
        if ( place != kNoPlace && ( traced.mEntries[place].mEntity != entity || !material ) ) {
            if ( traced.mEntries[place].mEntity != entity && !material ) {
                return;
            }

            ForgetMesh( place );
            place = kNoPlace;
        }

        if ( !material ) {
            return;
        }

        if ( place == kNoPlace ) {
            const auto index{ entt::to_entity( entity ) };

            if ( index >= traced.mPlaces.size() ) {
                traced.mPlaces.resize( usize{ index } + 1, kNoPlace );
            }

            traced.mPlaces[index] = place = as<u32>( traced.mEntries.size() );
            traced.mEntries.push_back( TracedMeshes::Entry{ .mEntity = entity } );
            traced.mInstances.emplace_back();
            traced.mIsReordered = true;
        }

        auto &entry{ traced.mEntries[place] };
        entry.mIsDue = true;

        if ( entry.mMaterial == material ) {
            return;
        }

        const auto [found, isNew]{ traced.mMaterials.try_emplace( material ) };
        found->second.mSource = material::SurfaceMaterialHandle{ material };
        ++found->second.mUsers;
        traced.mAreMaterialsStale |= isNew;

        if ( const auto before{ traced.mMaterials.find( entry.mMaterial ) }; before != traced.mMaterials.end() && --before->second.mUsers == 0 ) {
            traced.mMaterials.erase( before );
            traced.mAreMaterialsStale = true;
        }

        entry.mMaterial = material;
    }

    auto RayTracingModule::FindChangedMeshes( const World &scene ) -> eastl::vector<entt::entity> {
        auto &traced{ mTracedMeshes };
        const auto lights{ HashMeshLights( scene ) };

        // What every description depends on.
        u64 setup{ kRevisionHashSeed };
        Hash( setup, &scene );
        Hash( setup, mConfiguration.mPathTracingEnabled );
        Hash( setup, UsesClusters() );
        Hash( setup, mDenoiserDataBuffer.mHandle != FGResourceManager::kInvalidResourceHandle );
        Hash( setup, lights );

        const auto &changes{ scene.GetGeometryChanges() };
        bool isLost{};
        const auto pending{ changes->GetChangesSince( traced.mCursor, isLost ) };
        eastl::vector<entt::entity> changed{};

        if ( isLost || setup != traced.mSetup ) {
            traced = TracedMeshes{ .mSetup = setup, .mHasMeshLights = lights != 0 };

            for ( const auto entity: scene.GetRegistry().view<TagComponent, TransformComponent, MeshComponent, MaterialComponent>() ) {
                changed.push_back( entity );
            }

            // The raster scene takes in this frame's changes after this: what it holds of them is known a frame later.
            traced.mAgain = changed;
        }
        else {
            changed = eastl::move( traced.mAgain );
            traced.mAgain.clear();

            for ( const auto &change: pending ) {
                changed.push_back( change.mEntity );
                traced.mAgain.push_back( change.mEntity );
            }

            changed.insert( changed.end(), traced.mRestless.begin(), traced.mRestless.end() );

            // An actor that moves says so several times in a frame.
            eastl::sort( changed.begin(), changed.end() );
            changed.erase( eastl::unique( changed.begin(), changed.end() ), changed.end() );
        }

        traced.mCursor = changes->GetRevision();
        return changed;
    }

    // Meshes whose clusters rays could not meet yet, or no longer can.
    auto RayTracingModule::FollowMeshClusters() -> void {
        auto &traced{ mTracedMeshes };
        const auto revision{ UsesClusters() ? mGeometry->GetRayClusters()->GetMeshRevision() : u64{} };

        if ( revision == traced.mClusterRevision ) {
            return;
        }

        traced.mClusterRevision = revision;

        for ( usize place{}; place < traced.mEntries.size(); ++place ) {
            auto &entry{ traced.mEntries[place] };

            if ( !entry.mCanBeClusters ) {
                continue;
            }

            const auto &instance{ traced.mInstances[place] };
            const auto clusters{ mGeometry->FindRayClusters( entry.mFullMesh.GetPtr() ) };
            entry.mIsDue |= ( clusters ? clusters->mVirtualMesh : kVirtualNoIndex ) != instance.mVirtualMesh || ( clusters && clusters->mSerial != instance.mVirtualSerial );
        }
    }

    // The materials' records name their textures by place in one list, so all are packed again when one changes. Their
    // order is that of their addresses: every view of a world comes to the same records, and can share the packed scene.
    auto RayTracingModule::PackMeshMaterials() -> void {
        auto &traced{ mTracedMeshes };

        for ( auto &[source, material]: traced.mMaterials ) {
            material.mSource->UpdateTextureResidency();
            traced.mAreMaterialsStale |= material.mRevision != material.mSource->GetRevision() || material.mGraphRevision != material.mSource->GetGraph()->GetRevision();
        }

        // Pictures on screens join the same list, and are others each frame.
        if ( !traced.mAreMaterialsStale && !traced.mHasScreens ) {
            return;
        }

        eastl::vector<const material::SurfaceMaterial *> order{};
        order.reserve( traced.mMaterials.size() );

        for ( const auto &[source, material]: traced.mMaterials ) {
            order.push_back( source );
        }

        eastl::sort( order.begin(), order.end() );
        traced.mTables = {};

        for ( const auto *source: order ) {
            auto &material{ traced.mMaterials.find( source )->second };
            const auto record{ PackMaterial( *material.mSource, traced.mTables ) };
            const auto textures{ HashTextures( *material.mSource ) };
            material.mIsChanged = std::memcmp( &record, &material.mRecord, sizeof( record ) ) != 0 || textures != material.mTextures;
            material.mRecord = record;
            material.mTextures = textures;
            material.mRevision = material.mSource->GetRevision();
            material.mGraphRevision = material.mSource->GetGraph()->GetRevision();
        }

        for ( auto &entry: traced.mEntries ) {
            entry.mIsDue |= traced.mMaterials.find( entry.mMaterial )->second.mIsChanged;
        }

        traced.mAreMaterialsStale = false;
        traced.mIsChanged = true;
    }

    auto RayTracingModule::DescribeMesh( const World &scene, const u32 place ) -> void {
        auto &traced{ mTracedMeshes };
        auto &entry{ traced.mEntries[place] };
        entry.mIsDue = false;

        const auto &registry{ scene.GetRegistry() };
        const auto &windField{ scene.GetWindField() };
        const bool tracksGeometryHistory{ mDenoiserDataBuffer.mHandle != FGResourceManager::kInvalidResourceHandle };
        const auto entity{ entry.mEntity };
        const auto &transform{ registry.get<TransformComponent>( entity ) };
        const auto &mesh{ registry.get<MeshComponent>( entity ) };
        const auto &packed{ traced.mMaterials.find( entry.mMaterial )->second };
        const auto *physical{ packed.mSource.GetPtr() };

        MeshInstance item{};
        TracedMeshes::Entry next{ .mEntity = entity, .mMaterial = entry.mMaterial };
        const auto *node{ mesh.GetMesh() };
        // Simulated surfaces ( soft bodies, cloth ) only exist in the raster deformation cache.
        const auto *surface{ registry.try_get<DeformedMeshComponent>( entity ) };
        // So does what morph targets make of a mesh.
        const bool simulated{ ( surface && surface->mRevision != 0 ) || registry.all_of<MorphedMeshComponent>( entity ) };
        const auto fullMesh{ node ? node->GetRenderData() : MeshRenderDataHandle{} };
        // Rays meet the same version of a mesh that raster draws where it doesn't draw clusters.
        item.mMesh = mGeometry && fullMesh ? mGeometry->GetResidentMesh( fullMesh ) : fullMesh;
        item.mShadowOnly = mesh.IsShadowOnly();
        next.mFullMesh = fullMesh;
        next.mIsEmpty = !item.mMesh || item.mMesh->GetIndices().empty();
        next.mIsRestless = surface != nullptr || next.mIsEmpty || registry.all_of<MorphedMeshComponent>( entity );

        // A picture that is gone leaves the list of textures.
        const auto finish{ [&] {
            traced.mAreMaterialsStale |= entry.mIsScreen && !next.mIsScreen;
            entry = eastl::move( next );
        } };

        if ( next.mIsEmpty ) {
            traced.mIsChanged |= !entry.mIsEmpty || !entry.mIsRestless;
            finish();
            return;
        }

        item.mTransform = transform.GetWorldTransform();

        // The same decal layers raster gives the instance ( GeometryWorld ): automatic means the
        // default layer for still meshes and none for skinned ones; mesh decals take none. A mesh
        // decal is traced as the surface its material makes it, without raster's depth pull.
        const auto decalLayers{ mesh.GetDecalLayers() };
        item.mDecalLayers = decalLayers == MeshComponent::kDecalLayersAutomatic ? ( mesh.IsSkinned() ? 0u : kDecalLayerDefault )
                                                                               : decalLayers & kDecalLayersAll;
        item.mDecalLayers = mesh.IsDecalMesh() ? 0u : item.mDecalLayers;

        // Instances the raster scene holds are posed on the GPU from the same data its
        // geometry passes read ( RayTracing_Deform ), so skinning, displacement and wind
        // agree exactly and cost no CPU work. Anything else is posed here.
        const auto slot{ mGeometry ? mGeometry->FindInstanceSlot( entity ) : kGeometryInvalidIndex };
        const bool gpuCandidate{ slot != kGeometryInvalidIndex && mGeometry->FindMeshAllocation( item.mMesh.GetPtr() ) };

        // Until the raster scene has it.
        next.mIsRestless |= mGeometry && !gpuCandidate;

        const auto *skin{ registry.try_get<SkinnedMeshRenderer>( entity ) };
        const bool skinned{ skin && item.mMesh->IsSkinned() };
        next.mIsRestless |= skinned;

        // Skinning yields posed mesh-local positions for the BLAS. The palette holds the
        // skin's joints only; the animator's pose revision identifies it.
        u64 poseRevision{};

        if ( skinned && !gpuCandidate ) {
            const auto *animator{ scene.GetAnimation().Find( skin->GetAnimatorID() ) };
            const auto &binding{ node->GetSkinBinding() };

            if ( animator ) {
                const auto &pose{ animator->GetJointModelMatrices( binding.mRigIndex ) };
                item.mPalette.resize( binding.mJoints.size() );
                poseRevision = animator->GetPoseRevision( binding.mRigIndex );

                if ( !animation::BuildSkinningPalette( binding, { pose.data(), pose.size() }, { item.mPalette.data(), item.mPalette.size() } ) ) {
                    item.mPalette.clear();
                }
            }
        }

        // GPU-deformed instances take the raster transform below instead.
        if ( item.mPalette.empty() ) {
            item.mTransform *= node->GetSkinBinding().mBindPoseTransform;
        }

        item.mMaterialSource = packed.mSource;
        item.mMaterial = packed.mRecord;

        // A face is lit by the way its head looks, which the raster scene knows.
        if ( physical->GetModel() == material::SurfaceModel::eAnime && physical->GetAnime().mPart == material::AnimePart::eFace ) {
            item.mRasterInstance = slot == kGeometryInvalidIndex ? 0u : slot + 1u;
            next.mIsRestless = true;
        }

        auto &materialRecord{ item.mMaterial };

        // A screen's picture goes on top of its surface material.
        if ( const auto screen{ FindScreenContent( registry, entity ) }; screen && screen->mPicture ) {
            const auto picture{ screen->mPicture->HasPicture() ? screen->mPicture->GetTexture() : rhi::TextureHandle{} };

            ApplyVideoMaterial( materialRecord, VideoMaterialPacking{
                .mMaterial = screen->mMaterial,
                .mTexture = traced.mTables.AddTexture( picture ),
                .mSize = picture ? uint2{ picture->GetWidth(), picture->GetHeight() } : uint2{},
                .mFade = screen->mFade,
            } );
            FinishMaterialInfo( materialRecord );
            next.mIsScreen = true;
            next.mIsRestless = true;
        }

        if ( const auto *area{ traced.mHasMeshLights ? FindMeshAreaLight( scene, entity ) : nullptr } ) {
            // Reuse the mesh's actual posed triangles and texture UVs. The light supplies
            // radiance; the material still supplies scattering, alpha and the emission map.
            materialRecord.mEmission = float4{ glm::max( area->GetColor() * GetShaderIntensity( *area ), float3{ 0 } ), materialRecord.mEmission.w };
            materialRecord.mFlags.y &= ~kMaterialEmissionFollowsExposureBit;
            materialRecord.mFlags.y |= kMaterialAreaEmitterBit | ( area->IsTwoSided() ? kMaterialTwoSidedEmissionBit : 0u );
            materialRecord.mFlags.w |= material::kOpenPbrFeatureEmission;
            item.mMeshEmitter = true;
        }

        // Use the same scene time, root and controls as raster foliage. Baking
        // the displaced vertices also gives shadows/reflections the moving surface.
        const auto &foliage{ physical->GetFoliageWind() };
        next.mIsRestless |= foliage.mEnabled;

        if ( foliage.mEnabled && !item.mMesh->IsSkinned() ) {
            const auto root{ float3{ item.mTransform * float4{ 0, foliage.mRootHeight, 0, 1 } } };
            const auto velocity{ windField.Sample( root ) };
            // A calm field keeps the ordinary static BLAS cached.
            if ( velocity != float3{} ) {
                item.mFoliageMotion = { glm::clamp( foliage.mHeight, .01f, 100.0f ), glm::clamp( foliage.mTrunkBend, 0.0f, .25f ),
                    glm::clamp( foliage.mBranchMotion, 0.0f, 2.0f ), glm::clamp( foliage.mLeafFlutter, 0.0f, .5f ) };
                item.mFoliageShape = { foliage.mRootHeight, glm::clamp( foliage.mFrequency, 0.0f, 10.0f ), 0.0f, 0.0f };
                item.mFoliageWind = { velocity, windField.GetTime() };
                item.mFoliage = true;
            }
        }

        const auto &height{ physical->GetHeightMapping() };
        const bool displaced{ height.mMode == material::HeightMappingMode::eDisplacement && physical->IsTextureUsed( material::MapType::eHeight ) };
        next.mIsRestless |= displaced;

        item.mDeformed = ( gpuCandidate ? skinned || simulated : !item.mPalette.empty() ) || item.mFoliage || displaced;
        item.mGpuDeformed = item.mDeformed && gpuCandidate;

        // Only what never moves its vertices and gives no light: clusters come and go, while lights are chosen by their
        // triangles. Blended meshes have none.
        const float3 emission{ materialRecord.mEmission };
        next.mCanBeClusters = UsesClusters() && !item.mDeformed && !item.mMeshEmitter && emission.x <= 0.0f && emission.y <= 0.0f && emission.z <= 0.0f &&
                              materialRecord.mAlphaMode != as<u32>( material::AlphaMode::eBlend );

        if ( const auto clusters{ next.mCanBeClusters ? mGeometry->FindRayClusters( fullMesh.GetPtr() ) : eastl::nullopt } ) {
            item.mMesh = fullMesh;
            item.mVirtualMesh = clusters->mVirtualMesh;
            item.mVirtualSerial = clusters->mSerial;
        }

        // Local shape identity excludes shading and rigid motion for static meshes.
        item.mShapeRevision = kRevisionHashSeed;
        Hash( item.mShapeRevision, item.mVirtualMesh );
        Hash( item.mShapeRevision, item.mVirtualSerial );
        Hash( item.mShapeRevision, item.mMesh.GetPtr() );
        Hash( item.mShapeRevision, item.mMesh->GetRevision() );
        Hash( item.mShapeRevision, item.mMesh->GetTopologyHash() );

        if ( item.mGpuDeformed ) {
            // One region per instance, rewritten in place: pose, wind and displacement change
            // its contents, not the packed scene. Geometry passes place it with the raster
            // transform, so the trace must too.
            item.mSlot = slot;
            item.mTransform = mGeometry->GetInstanceTransform( slot );
            Hash( item.mShapeRevision, slot );
            Hash( item.mShapeRevision, item.mFoliage );
        }
        else {
            // Wind depends on world placement, so a CPU-posed BLAS includes that state.
            if ( !item.mPalette.empty() ) {
                Hash( item.mShapeRevision, skin->GetAnimatorID() );
                Hash( item.mShapeRevision, poseRevision );
            }

            if ( item.mFoliage ) {
                Hash( item.mShapeRevision, item.mFoliageMotion );
                Hash( item.mShapeRevision, item.mFoliageShape );
                Hash( item.mShapeRevision, item.mFoliageWind );
                Hash( item.mShapeRevision, item.mTransform );
            }

            if ( displaced ) {
                Hash( item.mShapeRevision, materialRecord.mHeightMapping );
                Hash( item.mShapeRevision, materialRecord.mUvTransform );
                Hash( item.mShapeRevision, materialRecord.mUvSets );
                Hash( item.mShapeRevision, physical->GetHeightImage().GetPtr() );
            }
        }

        // Keep radiance accumulation sensitive to pose, placement and material edits.
        next.mSceneHash = kRevisionHashSeed;
        Hash( next.mSceneHash, item.mShapeRevision );
        Hash( next.mSceneHash, item.mTransform );
        Hash( next.mSceneHash, item.mShadowOnly );
        Hash( next.mSceneHash, item.mDecalLayers );
        Hash( next.mSceneHash, item.mRasterInstance );
        Hash( next.mSceneHash, materialRecord );

        // Levels of detail, clusters and streamed textures come and go without changing what is there. A mesh that moves its
        // vertices has one shape for each pose.
        const auto lasting{ GetLastingRecord( materialRecord ) };
        next.mContentHash = kRevisionHashSeed;
        Hash( next.mContentHash, fullMesh.GetPtr() );
        Hash( next.mContentHash, fullMesh->GetRevision() );
        Hash( next.mContentHash, item.mDeformed ? item.mShapeRevision : u64{} );
        Hash( next.mContentHash, item.mTransform );
        Hash( next.mContentHash, item.mShadowOnly );
        Hash( next.mContentHash, item.mDecalLayers );
        Hash( next.mContentHash, lasting );
        Hash( next.mContentHash, packed.mTextures );
        Hash( next.mContentHash, next.mIsScreen ? next.mSceneHash : u64{} );

        next.mLightingHash = kRevisionHashSeed;
        Hash( next.mLightingHash, emission );
        Hash( next.mLightingHash, lasting.mFlags.y );

        // RR and NRD both interpolate previous vertices using current triangle
        // indices. Deformation/rigid movement preserve this mapping; swaps do not.
        // A rigid mesh carries its triangles along, so another version of it is no swap.
        if ( tracksGeometryHistory ) {
            const auto &shape{ item.mDeformed ? item.mMesh : fullMesh };
            next.mTopologyHash = kRevisionHashSeed;
            Hash( next.mTopologyHash, entity );
            Hash( next.mTopologyHash, shape.GetPtr() );
            Hash( next.mTopologyHash, item.mDeformed );
            Hash( next.mTopologyHash, item.mGpuDeformed );
            Hash( next.mTopologyHash, shape->GetVertexCount() );
            Hash( next.mTopologyHash, shape->GetIndices().size() );
            // Index streams are immutable and fingerprinted at import.
            Hash( next.mTopologyHash, shape->GetTopologyHash() );
        }

        const bool isSame{ next.mSceneHash == entry.mSceneHash && next.mTopologyHash == entry.mTopologyHash && next.mLightingHash == entry.mLightingHash && !entry.mIsEmpty };
        traced.mIsChanged |= !isSame || next.mIsRestless != entry.mIsRestless || next.mIsScreen != entry.mIsScreen;
        finish();

        if ( !isSame ) {
            traced.mInstances[place] = eastl::move( item );
        }
    }

    auto RayTracingModule::SumUpMeshes() -> void {
        auto &traced{ mTracedMeshes };
        traced.mIsChanged = false;
        traced.mRestless.clear();
        traced.mHasScreens = false;
        traced.mSceneHash = traced.mTables.mHash;
        traced.mContentHash = traced.mTables.mHash;
        traced.mTopologyHash = kRevisionHashSeed;
        traced.mLightingHash = kRevisionHashSeed;

        const auto add{ []( u64 &hash, const u64 value ) { hash = ( hash ^ value ) * kRevisionHashPrime; } };

        for ( const auto place: traced.mOrder ) {
            const auto &entry{ traced.mEntries[place] };

            if ( entry.mIsRestless ) {
                traced.mRestless.push_back( entry.mEntity );
            }

            if ( entry.mIsEmpty ) {
                continue;
            }

            traced.mHasScreens |= entry.mIsScreen;
            add( traced.mSceneHash, entry.mSceneHash );
            add( traced.mContentHash, entry.mContentHash );
            add( traced.mTopologyHash, entry.mTopologyHash );
            add( traced.mLightingHash, entry.mLightingHash );
        }
    }

    auto RayTracingModule::CollectMeshes( const World &scene ) -> void {
        MKT_BEGIN_PROFILER();

        auto &traced{ mTracedMeshes };

        for ( const auto entity: FindChangedMeshes( scene ) ) {
            FollowMesh( scene, entity );
        }

        FollowMeshClusters();
        PackMeshMaterials();

        // By actor, so that every view of a world has them in the same order.
        if ( traced.mIsReordered ) {
            traced.mOrder.resize( traced.mEntries.size() );

            for ( u32 place{}; place < traced.mOrder.size(); ++place ) {
                traced.mOrder[place] = place;
            }

            eastl::sort( traced.mOrder.begin(), traced.mOrder.end(), [&]( const u32 left, const u32 right ) {
                return traced.mEntries[left].mEntity < traced.mEntries[right].mEntity;
            } );
            traced.mIsReordered = false;
            traced.mIsChanged = true;
        }

        for ( const auto place: traced.mOrder ) {
            if ( traced.mEntries[place].mIsDue ) {
                DescribeMesh( scene, place );
            }
        }

        if ( traced.mIsChanged ) {
            SumUpMeshes();
        }
    }
}// namespace mikoto::renderer
