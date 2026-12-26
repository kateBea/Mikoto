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

// What rays may meet, collected from the world and packed for the GPU: instances, materials, lights,
// emitters and the light tree. Their shapes are in RayTracingGeometry.cc.

#include <bit>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>

#include <glm/gtc/matrix_inverse.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/Utility.hh>

#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <Material/Bssrdf.hh>
#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>
#include <Renderer/ForwardRenderer/Passes/WaterSimulationModule.hh>
#include <Renderer/ForwardRenderer/Passes/GrassModule.hh>
#include <Renderer/Grass/Grass.hh>
#include <Renderer/ForwardRenderer/Passes/HairModule.hh>
#include <Renderer/Hair/HairWorld.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>
#include <Renderer/RayTracing/RayTracing.hh>

#include <Scene/Components/ScreenContent.hh>
#include <Scene/Camera.hh>
#include <Scene/Components/DecalComponent.hh>
#include <Scene/World.hh>
#include <Scene/Wind.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;
    using namespace scene;

    // Least vertical and horizontal room, in metres, kept around a traced water plane's grid for
    // its waves; the water's own wave depth widens it.
    static constexpr f32 kWaterTraceBoundsMargin{ 2.0f };
    // How far an infinite ocean's traced grid reaches ( RayTracingWaterSurface_Comp ).
    static constexpr f32 kOceanTraceReach{ 8000.0f };

    // Near ( LOD 0 ) blade slots traced per terrain: 7 vertices and 5 triangles each. Slots no
    // blade fills this frame are inactive; blades past the budget are not traced.
    static constexpr u32 kRayGrassBladeBudget{ 65536 };

    // Strands traced per groom. A larger groom traces a subset spread over it ( GetHairStrandStride ),
    // each strand as much wider as it stands for more ( RayTracingHairSurface_Comp ).
    static constexpr u32 kRayHairStrandBudget{ 16384 };

    // DOTS: two crossed strips per traced strand.
    static constexpr u32 kRayHairStripsPerStrand{ 2 };

    // Hair traced outside path tracing ( hybrid reflections ) is a rough surface of its colour.
    static constexpr f32 kRayHairHybridRoughness{ 0.5f };

    using CachedMeshGeometry = WorldRayTracingData::CachedMeshGeometry;

    WorldRayTracingData::WorldRayTracingData() {
        // Packed shape streams: shading reads them and bottom levels build from their positions.
        mAttributes->mDescription = rhi::BufferCreateDescription{}
            .SetName( "RayTracing_Attributes" )
            .SetByteSize( 65'536 )
            .SetBufferUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopySource |
                BufferUsageFlagsBits::CopyDest | BufferUsageFlagsBits::AccelStructureBuildInput )
            .SetHeapType( HeapType::eDeviceLocal )
            .SetCpuAccessType( AccessType::eRead );
        mIndices->mDescription = rhi::BufferCreateDescription{}
            .SetName( "RayTracing_Indices" )
            .SetByteSize( kTriangleIndexCount * sizeof( u32 ) )
            .SetBufferUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopySource |
                BufferUsageFlagsBits::CopyDest | BufferUsageFlagsBits::AccelStructureBuildInput )
            .SetHeapType( HeapType::eDeviceLocal )
            .SetCpuAccessType( AccessType::eRead );
        // GPU-deformed shapes: written by RayTracing_Deform, read by builds and shading.
        mDeformed->mDescription = rhi::BufferCreateDescription{}
            .SetName( "RayTracing_Deformed" )
            .SetByteSize( 65'536 )
            .SetBufferUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopySource |
                BufferUsageFlagsBits::CopyDest | BufferUsageFlagsBits::AccelStructureBuildInput )
            .SetHeapType( HeapType::eDeviceLocal );
    }

    // The path tracer features ( kPathFeature* ) a scene's materials and surfaces use, which pick its
    // specialized path tracer. Each test covers its gate in the shaders: a material a gate would
    // skip always sets the gate's feature here.
    static auto GetScenePathFeatures( eastl::span<const Material> materials, eastl::span<const SurfaceInstance> surfaces ) -> u32 {
        u32 features{};

        // A material's OpenPBR lobes ( textures and graph included ) are the path tracer's low bits.
        for ( const auto &material: materials ) {
            features |= material.mFlags.w & ( kPathFeatureCutout | ( kPathFeatureCutout - 1u ) );
            features |= material.mFlags.x == kHairMaterialModel ? kPathFeatureHair : 0u;
            features |= material.mGraph.mProgram != 0 ? kPathFeatureMaterialGraph : 0u;
            features |= material.mSurface.w > 0.0f ? kPathFeatureDiffuseRoughness : 0u;
            features |= material.mConductorEta.w != 0.0f ? kPathFeatureMeasuredConductor : 0u;
        }

        for ( const auto &surface: surfaces ) {
            features |= surface.mKind == RaySurfaceKind::eTerrain ? kPathFeatureTerrain : 0u;
            features |= surface.mKind == RaySurfaceKind::eWater ? kPathFeatureWater : 0u;
            features |= surface.mKind == RaySurfaceKind::eHair ? kPathFeatureHair : 0u;
        }

        return features;
    }

    static constexpr f32 kPi{ 3.14159265358979323846f };

    // Emitted radiance of a packed material in shader units: OpenPBR's colour × luminance, or an
    // area emitter's light radiance.
    MKT_NODISCARD static auto GetMaterialEmission( const Material &material ) -> float3 {
        return float3{ material.mEmission };
    }

    // Area lights choose their own sidedness; emissive materials emit from both faces
    // exactly when they are double-sided.
    MKT_NODISCARD static auto IsEmissionTwoSided( const Material &material ) -> bool {
        const auto flags{ material.mFlags.y };

        if ( flags & kMaterialAreaEmitterBit ) {
            return ( flags & kMaterialTwoSidedEmissionBit ) != 0;
        }

        return ( flags & kMaterialDoubleSidedBit ) != 0;
    }

    // PBRT attaches radiance to the shape, independently of its scattering material.
    // A model-root light covers its descendant meshes; a nearer light overrides that binding.
    // https://pbr-book.org/4ed/Light_Sources/Area_Lights
    /** An IES profile on a point or spot light: its axes, and one plus its index in @p profiles in mProfileTangent.w until packed. */
    static auto AttachLightProfile( const LightObject &source, const float3 &axis, const float4x4 &world, Light &light,
        eastl::vector<const IesProfile *> &profiles ) -> void {
        const auto *profile{ source.GetIesProfile() };
        const f32 axisLength{ glm::length( axis ) };

        if ( !profile || axisLength <= 0.0f ) {
            return;
        }

        const float3 nadir{ axis / axisLength };
        float3 tangent{ float3{ world[0] } - nadir * glm::dot( float3{ world[0] }, nadir ) };
        tangent = glm::dot( tangent, tangent ) > 0.0f ? glm::normalize( tangent ) : glm::normalize( glm::cross( nadir, glm::abs( nadir.y ) < 0.9f ? float3{ 0, 1, 0 } : float3{ 1, 0, 0 } ) );

        profiles.push_back( profile );
        light.mProfileNadir = float4{ nadir, 0.0f };
        light.mProfileTangent = float4{ tangent, std::bit_cast<f32>( as<u32>( profiles.size() ) ) };
    }

    static auto FindMeshAreaLight( const World &scene, entt::entity entity ) -> const AreaLight * {
        const auto &registry{ scene.GetRegistry() };

        while ( entity != entt::null ) {
            if ( const auto *component{ registry.try_get<LightComponent>( entity ) };
                component && component->IsTypeActive( LightType::eAreaLight ) ) {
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

    // PBRT DiffuseAreaLight: constant emitted radiance on a finite shape.
    // Use a local XY rectangle facing +Z; two triangles share the existing emitter sampler.
    // https://pbr-book.org/4ed/Light_Sources/Area_Lights
    // https://pbr-book.org/4ed/Shapes/Triangle_Meshes
    static auto BuildRectangleEmitter( const AreaLight &light, const float4x4 &world,
        RectangleEmitter &shape ) -> bool {
        const auto halfSize{ 0.5f * light.GetSize() };
        const float3 radiance{ light.GetColor() * GetShaderIntensity( light ) };

        if ( halfSize.x <= 0.0f || halfSize.y <= 0.0f ) {
            return false;
        }

        const eastl::array<float2, 4> corners{
            float2{ -halfSize.x, -halfSize.y }, float2{ halfSize.x, -halfSize.y },
            float2{ halfSize.x, halfSize.y }, float2{ -halfSize.x, halfSize.y }
        };

        for ( usize index{}; index < corners.size(); ++index ) {
            shape.mCorners[index] = world * float4{ corners[index], 0, 1 };
        }

        // Keep the local +Z emission side under reflections, just as PBRT transforms normals.
        if ( glm::determinant( glm::mat3{ world } ) < 0.0f ) {
            eastl::swap( shape.mCorners[1], shape.mCorners[3] );
        }

        const auto normal{ glm::cross( shape.mCorners[1] - shape.mCorners[0], shape.mCorners[3] - shape.mCorners[0] ) };
        const f32 area{ glm::length( normal ) };

        if ( area <= 0.0f ) {
            return false;
        }

        shape.mNormal = normal / area;
        shape.mRadiance = glm::max( radiance, float3{ 0 } );
        shape.mTwoSided = light.IsTwoSided();
        return true;
    }

    auto RayTracingModule::PrepareScene( const scene::World *scene, const TextureHandle &environment ) -> void {
        SceneInputs inputs{};
        CollectEnvironment( environment, inputs );

        // Camera changes reset accumulation independently of the packed scene.
        Hash( inputs.mHash, scene );
        Hash( inputs.mHash, mMeshesVisible );
        Hash( inputs.mHash, mConfiguration.mPathTracingEnabled );
        Hash( inputs.mHash, inputs.mEnvironmentIndex );
        Hash( inputs.mHash, inputs.mCubeEnvironment );
        Hash( inputs.mHash, mViewEffects.mControl.x );
        if ( mViewEffects.mControl.x != 0 ) {
            Hash( inputs.mHash, mViewEffects.mAtmosphere.mSunDirection );
            Hash( inputs.mHash, mViewEffects.mAtmosphere.mSunIlluminance );
        }

        if ( scene ) {
            CollectMeshes( *scene, inputs );
            CollectSurfaces( *scene, inputs );
            CollectLights( *scene, inputs );
        }

        // Membership, mesh replacement and index ordering can change while the
        // total vertex count stays the same. Include correspondence in the cache key.
        Hash( inputs.mHash, inputs.mTopologyHash );

        // Arena repacking moves static meshes: their instance records hold the old offsets.
        Hash( inputs.mHash, mGeometry ? mGeometry->GetGeometryLayoutRevision() : u64{} );

        // Lighting changes need responsive histories, not new vertex/index data.
        Hash( inputs.mLightingHash, scene );
        Hash( inputs.mLightingHash, mViewEffects.mBackground.w );
        Hash( inputs.mLightingHash, mViewEffects.mAtmosphere.mSunDirection );
        Hash( inputs.mLightingHash, mViewEffects.mAtmosphere.mSunIlluminance );
        for ( const auto &light: inputs.mLights ) {
            Hash( inputs.mLightingHash, light );
        }
        for ( const auto &mesh: inputs.mMeshes ) {
            Hash( inputs.mLightingHash, GetMaterialEmission( mesh.mMaterial ) );
            Hash( inputs.mLightingHash, mesh.mMaterial.mFlags.y );
        }
        if ( mLightingRevision != inputs.mLightingHash ) {
            ResetAccumulation();
            mLightingRevision = inputs.mLightingHash;
        }

        for ( const auto &texture: inputs.mTextures ) {
            Hash( inputs.mHash, texture.GetPtr() );
        }

        TakeOpacityMicromaps();

        if ( mSharedRay->mPackedScene.mInstances.empty() || inputs.mHash != mSharedRay->mPackedSceneHash ) {
            auto next{ PackScene( inputs ) };

            // Shapes are object-space and packed in instance order, so moving objects
            // leaves the shape buffers byte-identical: only instance records (part of
            // the per-frame scene data) and the TLAS change. Keep the uploaded geometry
            // and rebuild just the acceleration structure.
            const auto &previous{ mSharedRay->mPackedScene };
            const bool sameBytes{ next.mAttributes == previous.mAttributes };

            // GPU-deformed regions keep their contents, and their BLAS, while the layout is
            // unchanged ( rigid motion repacks only instance records ). Anything else is
            // rewritten before the next build, its previous rows starting from the new pose.
            auto &deformed{ next.mDeformedShapes };
            bool sameDeformed{ mSharedRay->mDeformedValid && deformed.size() == previous.mDeformedShapes.size() };

            for ( usize index{}; sameDeformed && index < deformed.size(); ++index ) {
                sameDeformed = deformed[index].SameRegion( previous.mDeformedShapes[index] );
            }

            if ( sameDeformed ) {
                for ( usize index{}; index < deformed.size(); ++index ) {
                    const auto &old{ previous.mDeformedShapes[index] };
                    deformed[index].mRevision = old.mRevision;
                    deformed[index].mInputs = old.mInputs;
                    deformed[index].mSettle = old.mSettle;
                    next.mMeshes[deformed[index].mMesh].mRevision = old.mRevision;
                }
            }
            else {
                mSharedRay->mDeformedValid = false;
            }

            // Surface regions keep their contents the same way.
            auto &surfaces{ next.mSurfaceShapes };
            bool sameSurfaces{ mSharedRay->mSurfacesValid && surfaces.size() == previous.mSurfaceShapes.size() };

            for ( usize index{}; sameSurfaces && index < surfaces.size(); ++index ) {
                sameSurfaces = surfaces[index].SameRegion( previous.mSurfaceShapes[index] );
            }

            if ( sameSurfaces ) {
                for ( usize index{}; index < surfaces.size(); ++index ) {
                    const auto &old{ previous.mSurfaceShapes[index] };
                    surfaces[index].mRevision = old.mRevision;
                    surfaces[index].mInputs = old.mInputs;
                    surfaces[index].mSettle = old.mSettle;
                    next.mMeshes[surfaces[index].mMesh].mRevision = old.mRevision;
                }
            }
            else {
                mSharedRay->mSurfacesValid = false;
            }

            // The deformed buffer is sized by the geometry upload ( PrepareGeometryUpload ). GPU-deformed
            // arena shapes and surfaces add regions without packed bytes, so a layout that grew them
            // must go through that upload even when the packed buffers are byte-identical: skipping
            // it left the regions past the end of the buffer ( device lost in RayTracing_Deform ).
            const bool sameDeformedLayout{ next.mDeformedFloat4s == previous.mDeformedFloat4s };
            const bool shapesUnchanged{ sameBytes && next.mIndices == previous.mIndices && sameDeformedLayout &&
                                        mSharedRay->mUploadedRevision == mSharedRay->mGeometryRevision };

            mSharedRay->mPackedScene = eastl::move( next );
            ++mSharedRay->mGeometryRevision;
            mSharedRay->mPackedSceneHash = inputs.mHash;

            if ( shapesUnchanged ) {
                mSharedRay->mUploadedRevision = mSharedRay->mGeometryRevision;
            }
        }

        for ( usize index{}; index < mSharedRay->mPackedScene.mMaterialSources.size(); ++index ) {
            if ( const auto size{ mTextureRequests.GetSize( as<u32>( index ) ) }; size > 0 ) {
                mSharedRay->mPackedScene.mMaterialSources[index]->RequestTextures( size );
            }
        }

        // A newly executing view must observe current geometry even when another
        // view already packed/uploaded it. Previous-position history remains local.
        if ( mGeometryRevision == mSharedRay->mGeometryRevision ) {
            return;
        }
        const bool topologyChanged{ inputs.mTopologyHash != mTopologyHash || scene != mDenoiserScene };
        mGeometryRevision = mSharedRay->mGeometryRevision;
        if ( topologyChanged ) {
            ++mTopologyRevision;
        }
        mTopologyHash = inputs.mTopologyHash;
        mDenoiserScene = scene;

        ResetAccumulation();
    }

    auto RayTracingModule::CollectEnvironment( const TextureHandle &environment, SceneInputs &inputs ) const -> void {
        inputs.mEnvironmentIndex = inputs.AddTexture( environment );
        inputs.mCubeEnvironment = !environment;

        for ( const auto &face: mEnvironmentFaces ) {
            inputs.mCubeEnvironment &= face && face->GetDimension() == TextureDimension::eTexture2D;
        }

        inputs.mEnvironmentFaceBase = as<u32>( inputs.mTextures.size() );

        if ( inputs.mCubeEnvironment ) {
            // Raygen expects six contiguous entries, including duplicate face textures.
            for ( const auto &face: mEnvironmentFaces ) {
                inputs.mTextureIndices.try_emplace( face.GetPtr(), as<i32>( inputs.mTextures.size() ) );
                inputs.mTextures.push_back( face );
            }
        }
    }

    auto RayTracingModule::CollectMeshes( const scene::World &scene, SceneInputs &inputs ) const -> void {
        if ( !mMeshesVisible ) {
            return;
        }

        const auto &registry{ scene.GetRegistry() };
        const auto &windField{ scene.GetWindField() };
        const bool tracksGeometryHistory{ mDenoiserDataBuffer.mHandle != FGResourceManager::kInvalidResourceHandle };

        // Many instances share a material.
        ankerl::unordered_dense::map<const material::SurfaceMaterial *, Material> packed{};

        for ( const auto [entity, tag, transform, mesh, material]:
            registry.view<scene::TagComponent, scene::TransformComponent, scene::MeshComponent, scene::MaterialComponent>().each() ) {
            if ( !tag.IsActive() || !mesh.HasMesh() || mesh.IsReplaced() || !material.HasMaterial() ) {
                continue;
            }

            auto authored{ material.GetMaterialReference() };
            auto *physical{ dynamic_cast<material::SurfaceMaterial *>( authored.GetPtr() ) };

            if ( !physical ) {
                continue;
            }

            // DBuffer mesh decals change only the raster DBuffer; traced, they would be a surface of their own.
            if ( mesh.GetDecalMeshMode() == scene::MeshComponent::DecalMeshMode::eBuffer ) {
                continue;
            }

            MeshInstance item{};
            const auto *node{ mesh.GetMesh() };
            // Simulated surfaces ( soft bodies, cloth ) only exist in the raster deformation cache.
            const auto *surface{ registry.try_get<scene::DeformedMeshComponent>( entity ) };
            const bool simulated{ surface && surface->mRevision != 0 };
            const auto &fullMesh{ node->GetRenderData() };
            // Rays meet the same version of a mesh that raster draws where it doesn't draw clusters.
            item.mMesh = mGeometry ? mGeometry->GetResidentMesh( fullMesh ) : fullMesh;
            item.mShadowOnly = mesh.IsShadowOnly();

            if ( !item.mMesh || item.mMesh->GetIndices().empty() ) {
                continue;
            }

            item.mTransform = transform.GetWorldTransform();

            // The same decal layers raster gives the instance ( GeometryWorld ): automatic means the
            // default layer for still meshes and none for skinned ones; mesh decals take none. A mesh
            // decal is traced as the surface its material makes it, without raster's depth pull.
            const auto decalLayers{ mesh.GetDecalLayers() };
            item.mDecalLayers = decalLayers == scene::MeshComponent::kDecalLayersAutomatic ? ( mesh.IsSkinned() ? 0u : scene::kDecalLayerDefault )
                                                                                           : decalLayers & scene::kDecalLayersAll;
            item.mDecalLayers = mesh.IsDecalMesh() ? 0u : item.mDecalLayers;

            // Instances the raster scene holds are posed on the GPU from the same data its
            // geometry passes read ( RayTracing_Deform ), so skinning, displacement and wind
            // agree exactly and cost no CPU work. Anything else is posed here.
            const auto slot{ mGeometry ? mGeometry->FindInstanceSlot( entity ) : kGeometryInvalidIndex };
            const bool gpuCandidate{ slot != kGeometryInvalidIndex && mGeometry->FindMeshAllocation( item.mMesh.GetPtr() ) };

            const auto *skin{ registry.try_get<scene::SkinnedMeshRenderer>( entity ) };
            const bool skinned{ skin && item.mMesh->IsSkinned() };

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

                    if ( !animation::BuildSkinningPalette( binding, { pose.data(), pose.size() },
                             { item.mPalette.data(), item.mPalette.size() } ) ) {
                        item.mPalette.clear();
                    }
                }
            }

            // GPU-deformed instances take the raster transform below instead.
            if ( item.mPalette.empty() ) {
                item.mTransform *= node->GetSkinBinding().mBindPoseTransform;
            }

            item.mMaterialSource = material::SurfaceMaterialHandle{ physical };
            auto found{ packed.find( physical ) };

            if ( found == packed.end() ) {
                found = packed.emplace( physical, PackMaterial( *physical, inputs ) ).first;
            }

            item.mMaterial = found->second;
            auto &materialRecord{ item.mMaterial };

            // A screen's picture goes on top of its surface material.
            if ( const auto screen{ scene::FindScreenContent( registry, entity ) }; screen && screen->mPicture ) {
                const auto picture{ screen->mPicture->HasPicture() ? screen->mPicture->GetTexture() : rhi::TextureHandle{} };

                ApplyVideoMaterial( materialRecord, VideoMaterialPacking{
                    .mMaterial = screen->mMaterial,
                    .mTexture = inputs.AddTexture( picture ),
                    .mSize = picture ? uint2{ picture->GetWidth(), picture->GetHeight() } : uint2{},
                    .mFade = screen->mFade,
                } );
                FinishMaterialInfo( materialRecord );
            }

            if ( const auto *area{ mConfiguration.mPathTracingEnabled ? FindMeshAreaLight( scene, entity ) : nullptr } ) {
                // Reuse the mesh's actual posed triangles and texture UVs. The light supplies
                // radiance; the material still supplies scattering, alpha and the emission map.
                materialRecord.mEmission = float4{ glm::max( area->GetColor() * GetShaderIntensity( *area ), float3{ 0 } ), materialRecord.mEmission.w };
                materialRecord.mFlags.y |= kMaterialAreaEmitterBit | ( area->IsTwoSided() ? kMaterialTwoSidedEmissionBit : 0u );
                materialRecord.mFlags.w |= material::kOpenPbrFeatureEmission;
                item.mMeshEmitter = true;
            }

            // Use the same scene time, root and controls as raster foliage. Baking
            // the displaced vertices also gives shadows/reflections the moving surface.
            const auto &foliage{ physical->GetFoliageWind() };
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

            item.mDeformed = ( gpuCandidate ? skinned || simulated : !item.mPalette.empty() ) || item.mFoliage || displaced;
            item.mGpuDeformed = item.mDeformed && gpuCandidate;

            // Only what never moves its vertices, lets no ray through and gives no light: clusters come and go, while
            // coverage is baked per mesh, and lights are chosen by their triangles.
            const auto emission{ GetMaterialEmission( materialRecord ) };
            const bool canBeClusters{ UsesClusters() && !item.mDeformed && !item.mMeshEmitter && emission.x <= 0.0f && emission.y <= 0.0f && emission.z <= 0.0f &&
                                      materialRecord.mAlphaMode == as<u32>( material::AlphaMode::eOpaque ) };

            if ( const auto clusters{ canBeClusters ? mGeometry->FindRayClusters( fullMesh.GetPtr() ) : eastl::nullopt } ) {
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
            Hash( inputs.mHash, item.mShapeRevision );
            Hash( inputs.mHash, item.mTransform );
            Hash( inputs.mHash, item.mShadowOnly );
            Hash( inputs.mHash, materialRecord );

            // RR and NRD both interpolate previous vertices using current triangle
            // indices. Deformation/rigid movement preserve this mapping; swaps do not.
            // A rigid mesh carries its triangles along, so another version of it is no swap.
            if ( tracksGeometryHistory ) {
                const auto &mesh{ item.mDeformed ? item.mMesh : fullMesh };
                Hash( inputs.mTopologyHash, entity );
                Hash( inputs.mTopologyHash, mesh.GetPtr() );
                Hash( inputs.mTopologyHash, item.mDeformed );
                Hash( inputs.mTopologyHash, item.mGpuDeformed );
                Hash( inputs.mTopologyHash, mesh->GetVertexCount() );
                Hash( inputs.mTopologyHash, mesh->GetIndices().size() );
                // Index streams are immutable and fingerprinted at import. Hashing
                // their bytes here used to rescan each dragon for every instance,
                // every view, before even reaching the unchanged-scene cache.
                Hash( inputs.mTopologyHash, mesh->GetTopologyHash() );
            }
            inputs.mMeshes.push_back( eastl::move( item ) );
        }
    }

    auto RayTracingModule::GetTracedWaterMaterial( u32 entity, const scene::WaterRenderComponent &water,
        const material::SurfaceMaterial &source ) -> material::SurfaceMaterial & {
        u64 revision{ kRevisionHashSeed };
        Hash( revision, &source );
        Hash( revision, source.GetRevision() );
        Hash( revision, water.GetRevision() );

        auto &traced{ mTracedWaterMaterials[entity] };

        if ( !traced.mMaterial || traced.mInputs != revision ) {
            // Water is a volume: OpenPBR transmission with the appearance's scattering inside.
            const auto &appearance{ water.GetAppearance() };
            auto parameters{ source.GetOpenPbr() };
            parameters.mTransmission.mWeight = 1.0f;
            parameters.mTransmission.mScatter = appearance.mScattering;
            parameters.mTransmission.mScatterAnisotropy = appearance.mAnisotropy;
            parameters.mGeometry.mThinWalled = false;

            traced.mMaterial = material::SurfaceMaterialHandle::New( source );
            traced.mMaterial->SetModel( material::SurfaceModel::eOpenPbr );
            traced.mMaterial->SetOpenPbr( parameters );
            traced.mInputs = revision;
        }

        return *traced.mMaterial;
    }

    auto RayTracingModule::GetTracedGrassMaterial( u32 entity, const scene::LandscapeComponent &landscape ) -> material::SurfaceMaterial & {
        u64 revision{ kRevisionHashSeed };
        Hash( revision, landscape.GetRevision() );

        auto &traced{ mTracedGrassMaterials[entity] };

        if ( !traced.mMaterial || traced.mInputs != revision ) {
            traced.mMaterial = material::SurfaceMaterialHandle::New( "RayTracedGrass" );
            traced.mMaterial->SetDoubleSided( true );
            auto parameters{ traced.mMaterial->GetOpenPbr() };
            parameters.mSpecular.mRoughness = landscape.GetSurfaceSettings().mGrass.mRoughness;
            traced.mMaterial->SetOpenPbr( parameters );
            traced.mInputs = revision;
        }

        return *traced.mMaterial;
    }

    auto RayTracingModule::GetTracedHairMaterial( u32 entity, const scene::GroomComponent &groom ) -> material::SurfaceMaterial & {
        u64 revision{ kRevisionHashSeed };
        Hash( revision, groom.GetRevision() );

        auto &traced{ mTracedHairMaterials[entity] };

        if ( !traced.mMaterial || traced.mInputs != revision ) {
            // The single-pass colour's square root approximates the fibres' multiple scattering.
            const auto optics{ ComputeHairOptics( groom.GetAppearance() ) };
            traced.mMaterial = material::SurfaceMaterialHandle::New( "RayTracedHair" );
            traced.mMaterial->SetDoubleSided( true );
            auto parameters{ traced.mMaterial->GetOpenPbr() };
            parameters.mBase.mColor = glm::sqrt( optics.mColor );
            parameters.mBase.mMetalness = 0.0f;
            parameters.mSpecular.mRoughness = kRayHairHybridRoughness;
            traced.mMaterial->SetOpenPbr( parameters );
            traced.mInputs = revision;
        }

        return *traced.mMaterial;
    }

    auto RayTracingModule::CollectSurfaces( const scene::World &scene, SceneInputs &inputs ) -> void {
        if ( !mMeshesVisible ) {
            return;
        }

        const auto &registry{ scene.GetRegistry() };
        const bool tracksGeometryHistory{ mDenoiserDataBuffer.mHandle != FGResourceManager::kInvalidResourceHandle };

        // Surfaces never seen again drop their state: rebuilt below as each is found.
        auto previousWater{ eastl::move( mTracedWaterMaterials ) };
        mTracedWaterMaterials.clear();
        auto previousGrass{ eastl::move( mTracedGrassMaterials ) };
        mTracedGrassMaterials.clear();
        auto previousHair{ eastl::move( mTracedHairMaterials ) };
        mTracedHairMaterials.clear();

        const auto add{ [&]( const SurfaceInstance &surface ) {
            // Contents ( sculpting, waves ) are rewritten by RayTracing_Surfaces, not the packed scene.
            Hash( inputs.mHash, surface.mKind );
            Hash( inputs.mHash, surface.mEntity );
            Hash( inputs.mHash, surface.mRecord );
            Hash( inputs.mHash, surface.mColumns );
            Hash( inputs.mHash, surface.mRows );
            Hash( inputs.mHash, surface.mTransform );
            Hash( inputs.mHash, surface.mMaterial );
            Hash( inputs.mHash, surface.mHasHoles );

            if ( tracksGeometryHistory ) {
                Hash( inputs.mTopologyHash, surface.mKind );
                Hash( inputs.mTopologyHash, surface.mEntity );
                Hash( inputs.mTopologyHash, surface.mColumns );
                Hash( inputs.mTopologyHash, surface.mRows );
            }

            inputs.mSurfaces.push_back( surface );
        } };

        // The world packed here is shared by every view of it, so what is traced must not depend
        // on the view: surfaces come from the scene's components, and each view's writer finds its
        // own record for them by entity ( RayTracingModule::WriteSurfaces ). Water and grass
        // records are never stored in the packed scene.
        //
        // Water: planes on the uniform local grid of their resolution, an infinite ocean on a grid
        // around the camera, rivers on their strip. Only graphs that simulate the water before
        // tracing it ( path tracing ) can write them. Every view lists its waters in this order
        // ( WaterSimulationModule ), so the place in it is the water's record.
        if ( mWater && mHasWater ) {
            u32 next{};

            for ( const auto [entity, water, tag, transform]:
                registry.view<scene::WaterRenderComponent, scene::TagComponent, scene::TransformComponent>().each() ) {
                const auto grid{ WaterSimulationModule::GetTracedGrid( scene, entity ) };

                if ( !tag.IsActive() || grid.x < 2 || grid.y < 2 ) {
                    continue;
                }

                const u32 record{ next++ };
                const auto source{ water.GetMaterial() };

                if ( !source ) {
                    continue;
                }

                const u32 id{ entt::to_integral( entity ) };

                if ( auto found{ previousWater.find( id ) }; found != previousWater.end() ) {
                    mTracedWaterMaterials[id] = eastl::move( found->second );
                }

                // Waves and interactions displace the surface by at most about its wave depth.
                const f32 margin{ glm::max( water.GetAppearance().mWaveDepth, kWaterTraceBoundsMargin ) };
                const auto dimensions{ water.GetPlaneDimensions() };
                SurfaceInstance surface{
                    .mMaterial = PackWholeMaterial( GetTracedWaterMaterial( id, water, *source ), inputs ),
                    .mTransform = transform.GetWorldTransform(),
                    .mMinimum = { -margin, -margin, -margin },
                    .mMaximum = { dimensions.x + margin, margin, dimensions.y + margin },
                    .mEntity = id,
                    .mRecord = record,
                    .mColumns = grid.x,
                    .mRows = grid.y,
                    .mKind = RaySurfaceKind::eWater,
                };

                if ( water.GetShape() == scene::WaterShape::eRiver ) {
                    // The strip is in world space already.
                    const auto &sections{ registry.get<scene::RiverState>( entity ).mCourse->GetSections() };
                    surface.mTransform = float4x4{ 1.0f };
                    surface.mMinimum = surface.mMaximum = sections.front().mPosition;

                    for ( const auto &section: sections ) {
                        const f32 reach{ section.mHalfWidth * scene::RiverCourse::kOverhang + margin };
                        surface.mMinimum = glm::min( surface.mMinimum, section.mPosition - reach );
                        surface.mMaximum = glm::max( surface.mMaximum, section.mPosition + reach );
                    }
                }
                else if ( water.GetAppearance().mInfiniteOcean ) {
                    surface.mMinimum = { -kOceanTraceReach, -margin, -kOceanTraceReach };
                    surface.mMaximum = { kOceanTraceReach, margin, kOceanTraceReach };
                }

                add( surface );
            }
        }

        // Each terrain's near grass blades, world-space strips written every frame into a fixed
        // number of slots ( blades change with the camera; the slots do not ). Imported tuft
        // meshes are not traced yet.
        if ( mGrass && mHasGrass ) {
            for ( const auto [entity, tag, transform, landscape]:
                registry.view<scene::TagComponent, scene::TransformComponent, scene::LandscapeComponent>().each() ) {
                const auto &settings{ landscape.GetSurfaceSettings().mGrass };

                if ( !tag.IsActive() || !settings.mEnabled || settings.mUseCustomMesh ) {
                    continue;
                }

                const u32 id{ entt::to_integral( entity ) };

                if ( auto found{ previousGrass.find( id ) }; found != previousGrass.end() ) {
                    mTracedGrassMaterials[id] = eastl::move( found->second );
                }

                // World bounds: the landscape's box, raised by the tallest blade.
                const auto &world{ landscape.GetWorldDescription() };
                const f32 bottom{ world.mBaseElevation };
                const f32 top{ world.mBaseElevation + world.mHeightScale };
                const float3 low{ world.mOrigin.x, glm::min( bottom, top ), world.mOrigin.y };
                const float3 high{ world.mOrigin.x + as<f32>( world.GetResolutionX() - 1 ) * world.mVertexSpacing,
                    glm::max( bottom, top ) + glm::abs( settings.mHeight ) * ( 1.0f + glm::abs( settings.mHeightVariation ) ),
                    world.mOrigin.y + as<f32>( world.GetResolutionY() - 1 ) * world.mVertexSpacing };
                const auto landscapeWorld{ transform.GetWorldTransform() };
                float3 minimum{ std::numeric_limits<f32>::max() };
                float3 maximum{ std::numeric_limits<f32>::lowest() };

                for ( u32 corner{}; corner < 8; ++corner ) {
                    const float3 local{ corner & 1 ? high.x : low.x, corner & 2 ? high.y : low.y, corner & 4 ? high.z : low.z };
                    const float3 point{ landscapeWorld * float4{ local, 1.0f } };
                    minimum = glm::min( minimum, point );
                    maximum = glm::max( maximum, point );
                }

                add( SurfaceInstance{
                    .mMaterial = PackWholeMaterial( GetTracedGrassMaterial( id, landscape ), inputs ),
                    .mTransform = float4x4{ 1.0f },
                    .mMinimum = minimum,
                    .mMaximum = maximum,
                    .mEntity = id,
                    .mColumns = kGrassLowBladeVertexCount,
                    .mRows = kRayGrassBladeBudget,
                    .mKind = RaySurfaceKind::eGrass,
                } );
            }
        }

        // Each groom's strands as DOTS, rewritten every frame from the world's simulated strands
        // ( HairWorld ) in world space. Bounds are the rest box in the entity's pose, widened by
        // the groom's size, which bounds where simulation can carry a strand.
        if ( mHair && mHasHair ) {
            for ( const auto [entity, tag, transform, component, strands]:
                registry.view<scene::TagComponent, scene::TransformComponent, scene::GroomComponent, scene::GroomStrands>().each() ) {
                if ( !tag.IsActive() ) {
                    continue;
                }

                const auto &groom{ strands.GetGroom() };

                if ( !groom || !groom->IsValid() || groom->mPointsPerStrand < 2 ) {
                    continue;
                }

                const u32 id{ entt::to_integral( entity ) };

                if ( auto found{ previousHair.find( id ) }; found != previousHair.end() ) {
                    mTracedHairMaterials[id] = eastl::move( found->second );
                }

                const auto world{ transform.GetWorldTransform() };
                const f32 scale{ glm::max( glm::length( float3{ world[0] } ), glm::max( glm::length( float3{ world[1] } ), glm::length( float3{ world[2] } ) ) ) };
                const f32 reach{ glm::length( groom->mMaximum - groom->mMinimum ) * scale };
                float3 minimum{ std::numeric_limits<f32>::max() };
                float3 maximum{ std::numeric_limits<f32>::lowest() };

                for ( u32 corner{}; corner < 8; ++corner ) {
                    const float3 local{ corner & 1 ? groom->mMaximum.x : groom->mMinimum.x, corner & 2 ? groom->mMaximum.y : groom->mMinimum.y,
                        corner & 4 ? groom->mMaximum.z : groom->mMinimum.z };
                    const float3 point{ world * float4{ local, 1.0f } };
                    minimum = glm::min( minimum, point );
                    maximum = glm::max( maximum, point );
                }

                auto material{ PackWholeMaterial( GetTracedHairMaterial( id, component ), inputs ) };

                if ( mConfiguration.mPathTracingEnabled ) {
                    const auto optics{ ComputeHairOptics( component.GetAppearance() ) };
                    material.mFlags.x = kHairMaterialModel;
                    material.mTransmission = optics.mTrace;
                    // w: the strands bring their own color ( EvaluateHairSurface ).
                    const auto *drawn{ mHair->GetWorld() ? mHair->GetWorld()->FindGroom( id ) : nullptr };
                    material.mTransmissionScatter = float4{ optics.mAbsorption, drawn && drawn->mHasMaterial ? 1.0f : 0.0f };
                    material.mFeatures |= kMaterialFeatureVolume;
                }

                const u32 traced{ glm::min( groom->GetStrandCount(), kRayHairStrandBudget ) };

                add( SurfaceInstance{
                    .mMaterial = material,
                    .mTransform = float4x4{ 1.0f },
                    .mMinimum = minimum - reach,
                    .mMaximum = maximum + reach,
                    .mEntity = id,
                    .mColumns = 2 * ( groom->mPointsPerStrand - 1 ) + 1,
                    .mRows = kRayHairStripsPerStrand * traced,
                    .mKind = RaySurfaceKind::eHair,
                } );
            }
        }

        if ( !mTerrain || !mTerrainMaterial || !mHasTerrain ) {
            return;
        }

        // Only grids the terrain module generated: a landscape it skipped has no vertices to copy.
        // Its index is also its record in TerrainModuleInfo::mSurfaces.
        const auto &terrains{ mTerrain->GetTerrains() };

        for ( u32 record{}; record < terrains.size(); ++record ) {
            const auto &terrain{ terrains[record] };
            const auto *tag{ registry.valid( terrain.mEntity ) ? registry.try_get<scene::TagComponent>( terrain.mEntity ) : nullptr };
            const auto *transform{ tag ? registry.try_get<scene::TransformComponent>( terrain.mEntity ) : nullptr };

            if ( !tag || !tag->IsActive() || !transform ) {
                continue;
            }

            const auto &world{ terrain.mWorld };
            const u32 columns{ world.GetResolutionX() };
            const u32 rows{ world.GetResolutionY() };

            if ( columns < 2 || rows < 2 ) {
                continue;
            }

            const auto range{ terrain.mHeights->GetRange() };
            const f32 bottom{ world.mBaseElevation + range.x * world.mHeightScale };
            const f32 top{ world.mBaseElevation + range.y * world.mHeightScale };

            SurfaceInstance surface{
                .mMaterial = PackWholeMaterial( *mTerrainMaterial, inputs ),
                .mTransform = transform->GetWorldTransform(),
                .mMinimum = { world.mOrigin.x, glm::min( bottom, top ), world.mOrigin.y },
                .mMaximum = { world.mOrigin.x + as<f32>( columns - 1 ) * world.mVertexSpacing, glm::max( bottom, top ),
                    world.mOrigin.y + as<f32>( rows - 1 ) * world.mVertexSpacing },
                .mEntity = entt::to_integral( terrain.mEntity ),
                .mRecord = record,
                .mColumns = columns,
                .mRows = rows,
                .mKind = RaySurfaceKind::eTerrain,
                .mHasHoles = terrain.mHoles != nullptr,
            };

            // So is ground its material graph cuts out.
            surface.mHasHoles |= ( surface.mMaterial.mFlags.w & material::kOpenPbrFeatureCutout ) != 0;

            add( surface );
        }
    }

    auto RayTracingModule::AppendBladeStrips( GeometryData &next, u32 bladeVertices, u32 blades ) -> ShapeRange {
        // Strip vertex k of a blade sits at height t = row / pairs on side s = -1, +1 ( the
        // tip at s = 0 ), as GrassBladeCoordinates; its UV is ( ( s + 1 ) / 2, t ).
        const u32 pairs{ ( bladeVertices - 1 ) / 2 };
        const u32 vertices{ bladeVertices * blades };
        const usize base{ ( next.mAttributes.size() + 15 ) & ~usize{ 15 } };
        next.mAttributes.resize( base + usize{ vertices } * sizeof( float2 ) );

        for ( u32 vertex{}; vertex < vertices; ++vertex ) {
            const u32 strip{ vertex % bladeVertices };
            const bool tip{ strip == pairs * 2 };
            const f32 side{ tip ? 0.0f : ( strip & 1 ) != 0 ? 1.0f : -1.0f };
            const float2 uv{ ( side + 1.0f ) * 0.5f, tip ? 1.0f : as<f32>( strip / 2 ) / as<f32>( pairs ) };
            std::memcpy( next.mAttributes.data() + base + usize{ vertex } * sizeof( float2 ), &uv, sizeof( uv ) );
        }

        const u32 trianglesPerBlade{ bladeVertices - 2 };

        ShapeRange shape{
            .mFirstIndex = as<u32>( next.mIndices.size() ),
            .mIndexCount = blades * trianglesPerBlade * kTriangleIndexCount,
            .mVertexCount = vertices,
        };

        shape.mStreams[as<usize>( MeshStream::UV0 )] = as<u32>( base );
        shape.mStreams[as<usize>( MeshStream::UV1 )] = as<u32>( base );

        // The strip as a list: every other triangle swaps its first two corners to keep one winding.
        next.mIndices.reserve( next.mIndices.size() + shape.mIndexCount );

        for ( u32 blade{}; blade < blades; ++blade ) {
            const u32 first{ blade * bladeVertices };

            for ( u32 triangle{}; triangle < trianglesPerBlade; ++triangle ) {
                const u32 corner{ first + triangle };
                const bool odd{ ( triangle & 1 ) != 0 };
                next.mIndices.insert( next.mIndices.end(), { odd ? corner + 1 : corner, odd ? corner : corner + 1, corner + 2 } );
            }
        }

        return shape;
    }

    auto RayTracingModule::PackSceneSurfaces( GeometryData &next, eastl::span<const SurfaceInstance> surfaces,
        eastl::vector<Material> &materials, eastl::vector<const MeshRenderData *> &sources ) -> void {
        // One static grid ( UVs and indices ) per size, shared by every surface of that size.
        // Positions, normals and colours live in each surface's own region of the deformed buffer.
        eastl::hash_map<u64, ShapeRange> grids{};

        for ( const auto &surface: surfaces ) {
            const u32 columns{ surface.mColumns };
            const u32 rows{ surface.mRows };
            const u32 vertices{ columns * rows };
            u64 gridKey{ kRevisionHashSeed };
            // Grass and hair share the strip topology.
            const bool strips{ surface.mKind == RaySurfaceKind::eGrass || surface.mKind == RaySurfaceKind::eHair };
            Hash( gridKey, strips );
            Hash( gridKey, columns );
            Hash( gridKey, rows );

            auto grid{ grids.find( gridKey ) };

            if ( grid == grids.end() && strips ) {
                grid = grids.emplace( gridKey, AppendBladeStrips( next, columns, rows ) ).first;
            }

            if ( grid == grids.end() ) {
                // UVs span the grid, as the raster terrain's do; both UV sets share them. Not a
                // packed shape: it has no position stream for the history capture to read.
                const usize base{ ( next.mAttributes.size() + 15 ) & ~usize{ 15 } };
                next.mAttributes.resize( base + usize{ vertices } * sizeof( float2 ) );

                for ( u32 row{}; row < rows; ++row ) {
                    for ( u32 column{}; column < columns; ++column ) {
                        const float2 uv{ as<f32>( column ) / as<f32>( columns - 1 ), as<f32>( row ) / as<f32>( rows - 1 ) };
                        std::memcpy( next.mAttributes.data() + base + usize{ row * columns + column } * sizeof( float2 ), &uv, sizeof( uv ) );
                    }
                }

                ShapeRange shape{
                    .mFirstIndex = as<u32>( next.mIndices.size() ),
                    .mIndexCount = ( columns - 1 ) * ( rows - 1 ) * 2 * kTriangleIndexCount,
                    .mVertexCount = vertices,
                };

                shape.mStreams[as<usize>( MeshStream::UV0 )] = as<u32>( base );
                shape.mStreams[as<usize>( MeshStream::UV1 )] = as<u32>( base );

                // Two triangles per cell, wound so the geometric normal faces +Y ( up the grid ).
                next.mIndices.reserve( next.mIndices.size() + shape.mIndexCount );

                for ( u32 row{}; row + 1 < rows; ++row ) {
                    for ( u32 column{}; column + 1 < columns; ++column ) {
                        const u32 corner{ row * columns + column };
                        const u32 below{ corner + columns };
                        next.mIndices.insert( next.mIndices.end(), { corner, below, corner + 1, below, below + 1, corner + 1 } );
                    }
                }

                grid = grids.emplace( gridKey, shape ).first;
            }

            const u32 region{ next.mDeformedFloat4s };
            next.mDeformedFloat4s += kRaySurfaceBlocks * vertices;

            ShapeRange shape{ grid->second };
            shape.mHistoryVertex = region + 2 * vertices;
            shape.mFlags = kRayInstanceDeformedBit | kRayInstanceSurfaceBit;
            shape.mSurface = ( as<u32>( surface.mKind ) << kRaySurfaceKindShift ) | ( surface.mRecord & kRaySurfaceRecordMask );
            shape.mMinimum = surface.mMinimum;
            shape.mMaximum = surface.mMaximum;
            shape.mRevision = kRevisionHashSeed;
            Hash( shape.mRevision, surface.mEntity );
            Hash( shape.mRevision, region );

            // Water and hair move their own vertices. Grass puts other blades into its slots all the time,
            // and boxes that followed them would span the field. Terrain stays as it is until it is edited.
            if ( surface.mKind != RaySurfaceKind::eTerrain ) {
                shape.mShape = shape.mRevision;
                Hash( shape.mShape, surface.mKind );
                shape.mUpdate = surface.mKind == RaySurfaceKind::eGrass ? rhi::AccelStructureUpdate::eNever : rhi::AccelStructureUpdate::eRefit;
            }

            // Region blocks: positions, normals, previous positions, colours ( kRaySurfaceBlocks ).
            shape.mStreams[as<usize>( MeshStream::Position )] = region * kRayDeformedStride;
            shape.mStreams[as<usize>( MeshStream::Normal )] = ( region + vertices ) * kRayDeformedStride;
            shape.mStreams[as<usize>( MeshStream::Color )] = ( region + 3 * vertices ) * kRayDeformedStride;

            next.mSurfaceShapes.push_back( WorldRayTracingData::SurfaceShape{
                .mEntity = surface.mEntity,
                .mRecord = surface.mRecord,
                .mRegion = region,
                .mColumns = columns,
                .mRows = rows,
                .mMesh = as<u32>( next.mMeshes.size() ),
                .mKind = surface.mKind,
                .mRevision = shape.mRevision,
            } );

            const u32 materialIndex{ as<u32>( materials.size() ) };
            materials.push_back( surface.mMaterial );
            sources.push_back( nullptr );
            AppendInstance( next, surface.mTransform, materialIndex, surface.mMaterial, shape );

            // Holes, and the water a boat's hull keeps out, are open where a ray meets them.
            next.mMeshes.back().mIsOpaque &= !surface.mHasHoles && surface.mKind != RaySurfaceKind::eWater;
        }
    }

    auto RayTracingModule::PackWholeMaterial( material::SurfaceMaterial &source, SceneInputs &inputs ) const -> Material {
        source.RequestTextures();
        return PackMaterial( source, inputs );
    }

    auto RayTracingModule::PackMaterial( material::SurfaceMaterial &source, SceneInputs &inputs ) const -> Material {
        // Resolve streamed textures before building the material's descriptor indices.
        source.UpdateTextureResidency();

        auto result{ PackMaterialInfo( source ) };

        // Every map OpenPBR reads enters the scene's texture list; ambient occlusion is raster's.
        PackMaterialTextures( source, result, [&]( material::MapType type ) -> i32 {
            return type == material::MapType::eOcclusion ? kInvalidTextureID : inputs.AddTexture( source.GetTexture( type ) );
        } );

        // Unconnected constants have already updated the native factors. Only
        // connected expressions need a binding lookup in the ray hit shader.
        const auto &program{ source.GetGraph()->GetProgram() };

        if ( program.mHeader.mOptions.w != 0 ) {
            const auto [graphIndex, added]{ inputs.mGraphIndices.try_emplace( &source, as<u32>( inputs.mGraphPrograms.size() ) ) };

            if ( added ) {
                inputs.mGraphPrograms.push_back( &program );
                Hash( inputs.mHash, source.GetGraph()->GetRevision() );
            }

            // CPU-only token, resolved to a view-local binding before frame upload.
            result.mGraph.mProgram = graphIndex->second + 1;
        }

        // Transmission and subsurface belong to full path tracing: hybrid reflection rays shade
        // the opaque lobes only.
        if ( !mConfiguration.mPathTracingEnabled ) {
            result.mTransmissionColorWeight.w = 0.0f;
            result.mSubsurfaceColorWeight.w = 0.0f;
            result.mFlags.w &= ~( material::kOpenPbrFeatureTransmission | material::kOpenPbrFeatureSubsurface | material::kOpenPbrFeatureDispersion );
        }

        FinishMaterialInfo( result );
        return result;
    }

    auto RayTracingModule::CollectLights( const scene::World &scene, SceneInputs &inputs ) const -> void {
        const auto &registry{ scene.GetRegistry() };

        for ( const auto [entity, tag, transform, component]:
            registry.view<scene::TagComponent, scene::TransformComponent, scene::LightComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            Light light{};
            const auto type{ component.GetActiveType() };
            const auto &world{ transform.GetWorldTransform() };
            light.mPositionType = core::float4{ core::float3{ world[3] }, static_cast<float>( type ) };

            if ( type == LightType::eAreaLight ) {
                // Explicit area lights belong only to path tracing, including their visible surfaces.
                RectangleEmitter shape{};

                const auto &area{ component.Get<AreaLight>() };

                if ( mConfiguration.mPathTracingEnabled && mMeshesVisible && area.GetShape() == AreaLightShape::eRectangle &&
                     BuildRectangleEmitter( area, world, shape ) ) {
                    HashBytes( inputs.mHash, shape.mCorners.data(), sizeof( shape.mCorners ) );
                    Hash( inputs.mHash, shape.mRadiance );
                    Hash( inputs.mHash, shape.mTwoSided );
                    inputs.mRectangleEmitters.push_back( shape );
                    if ( mDenoiserDataBuffer.mHandle ) {
                        // Rectangle vertices follow mesh vertices in the packed scene.
                        Hash( inputs.mTopologyHash, entity );
                    }
                }

                continue;
            }
            else if ( type == LightType::eDirectional ) {
                const auto &source{ component.Get<DirectionalLight>() };
                light.mDirectionRadius = core::float4{ source.GetWorldDirection( world ), 0.0f };
                // Intensities in shader units ( GetShaderIntensity, LightUnits.hh ), as raster takes them.
                light.mColorIntensity = core::float4{ source.GetColor(), GetShaderIntensity( source ) };
                // Preserve emitter size for hybrid rays too. Zeroing it here
                // made the shader see a delta light regardless of the Inspector.
                // Hashing the complete light below also invalidates its shadow
                // average immediately when angular/source radius changes.
                light.mSpot.z = glm::radians( source.GetAngularRadius() );
            }
            else if ( type == LightType::ePoint ) {
                const auto &source{ component.Get<PointLight>() };
                light.mDirectionRadius.w = source.GetRadius();
                light.mColorIntensity = core::float4{ source.GetColor(), GetShaderIntensity( source ) };
                light.mSpot.z = source.GetSourceRadius();
                // As raster's ( PrepassModule ): a point light's profile hangs along the entity's down.
                AttachLightProfile( source, -float3{ world[1] }, world, light, inputs.mLightProfiles );
            }
            else if ( type == LightType::eSpot ) {
                const auto &source{ component.Get<SpotLight>() };
                light.mDirectionRadius = core::float4{ source.GetWorldDirection( world ), source.GetRadius() };
                light.mColorIntensity = core::float4{ source.GetColor(), GetShaderIntensity( source ) };
                light.mSpot = core::float4{ source.GetCutOff(), source.GetOuterCutOff(), 0.0f, 0.0f };
                AttachLightProfile( source, source.GetWorldDirection( world ), world, light, inputs.mLightProfiles );
            }
            else {
                continue;
            }

            inputs.mLights.push_back( light );
            Hash( inputs.mHash, light );

            // Another profile under the same index is another scene.
            if ( std::bit_cast<u32>( light.mProfileTangent.w ) != 0 ) {
                Hash( inputs.mHash, inputs.mLightProfiles.back() );
            }
        }
    }

    auto RayTracingModule::PackScene( SceneInputs &inputs ) -> GeometryData {
        GeometryData next{};
        next.mTextures = eastl::move( inputs.mTextures );

        eastl::vector<Material> materials{};
        eastl::vector<const MeshRenderData *> sources{};
        PackSceneMeshes( next, inputs.mMeshes, materials, sources );
        PackSceneSurfaces( next, inputs.mSurfaces, materials, sources );
        AppendRectangleEmitters( next, inputs, materials, sources );

        // Keep the TLAS bindable for sky-only scenes using a masked-out triangle.
        if ( next.mInstances.empty() ) {
            const eastl::array<float3, kTriangleIndexCount> zeros{};
            const eastl::array<float4, kTriangleIndexCount> colors{};
            const eastl::array<float2, kTriangleIndexCount> uvs{};

            CachedMeshGeometry triangle{};
            BuildShapeStreams( triangle, zeros, zeros, colors, uvs, uvs );
            triangle.mIndices = { 0, 1, 2 };
            materials.resize( 1 );

            AppendInstance( next, float4x4{ 1.0f }, 0, materials.back(), AppendPackedShape( next, triangle ) );
            next.mMeshes.back().mMask = 0;
            sources.push_back( nullptr );
        }

        const auto triangleCount{ next.mTriangleCount };

        // Directional lights first: the shader samples them as infinite lights by index.
        eastl::stable_partition( inputs.mLights.begin(), inputs.mLights.end(), []( const Light &light ) {
            return light.mPositionType.w == as<f32>( LightType::eDirectional );
        } );

        eastl::vector<LightBounds> emitterBounds{};
        auto emitters{ CollectTriangleEmitters( next, materials, sources, triangleCount, emitterBounds ) };
        const auto tree{ BuildSceneLightTree( inputs.mLights, emitters, emitterBounds ) };
        PackSceneData( next, inputs, materials, emitters );
        AppendLightTree( next, tree );

        return next;
    }

    auto RayTracingModule::AppendRectangleEmitters( GeometryData &next, const SceneInputs &inputs,
        eastl::vector<Material> &materials, eastl::vector<const MeshRenderData *> &sources ) -> void {
        // Bake rectangular lights into the path-only BLAS so camera, reflection and shadow
        // rays see the same surface sampled by next-event estimation. Radiance has no range cutoff.
        for ( const auto &shape: inputs.mRectangleEmitters ) {
            // A black, rough pure emitter: sided emission is independent of opaque visibility.
            const u32 sides{ shape.mTwoSided ? kMaterialDoubleSidedBit | kMaterialTwoSidedEmissionBit : 0u };

            Material material{};
            material.mBaseColorWeight = float4{ 0.0f, 0.0f, 0.0f, 1.0f };
            material.mSpecularColorWeight = float4{ 0.0f };
            material.mEmission = float4{ shape.mRadiance, 1.0f };
            material.mSurface.y = 1.0f;
            material.mFlags.y = kMaterialAreaEmitterBit | kMaterialPureEmitterBit | sides;
            material.mFlags.w = material::kOpenPbrFeatureEmission;
            const u32 materialIndex{ as<u32>( materials.size() ) };
            materials.push_back( material );

            // The quad's corners are already in world space: an identity-placed shape.
            const eastl::array<float3, 4> normals{ shape.mNormal, shape.mNormal, shape.mNormal, shape.mNormal };
            const eastl::array<float4, 4> colors{ float4{ 1 }, float4{ 1 }, float4{ 1 }, float4{ 1 } };
            const eastl::array<float2, 4> uvs{};

            CachedMeshGeometry quad{};
            BuildShapeStreams( quad, shape.mCorners, normals, colors, uvs, uvs );
            quad.mIndices = { 0, 1, 2, 0, 2, 3 };

            AppendInstance( next, float4x4{ 1.0f }, materialIndex, material, AppendPackedShape( next, quad ) );
            sources.push_back( nullptr );
        }
    }

    auto RayTracingModule::CollectTriangleEmitters( const GeometryData &next, eastl::span<const Material> materials,
        eastl::span<const MeshRenderData *const> sources, u32 triangleCount, eastl::vector<LightBounds> &bounds ) -> eastl::vector<Emitter> {
        // Every emissive triangle is a DiffuseAreaLight ( PBRT v4 12.5.1 ). Its bounds for the light
        // tree ( DiffuseAreaLight::Bounds ) are the triangle's box, power
        //   phi = max( L_e ) A pi ( x2 when two-sided ),
        // and the emission cones of a diffuse surface: theta_o = 0 around the normal, theta_e = pi / 2.
        // Ids follow instance order, so the list stays sorted by global triangle id for the
        // shader's binary search.
        eastl::vector<Emitter> emitters{};
        bounds.clear();

        for ( u32 instanceIndex{}; instanceIndex < next.mInstances.size(); ++instanceIndex ) {
            const auto &instance{ next.mInstances[instanceIndex] };
            const auto &material{ materials[instance.mMaterial] };
            const auto emission{ GetMaterialEmission( material ) };
            const f32 radiance{ glm::max( emission.x, glm::max( emission.y, emission.z ) ) };
            const bool twoSided{ IsEmissionTwoSided( material ) };

            if ( radiance <= 0.0f ) {
                continue;
            }

            // The shader's geometric normal is the object-space winding normal carried by the
            // inverse transpose; for world-space edges that is their cross product times sign( det ).
            const float3x3 linear{ float3{ instance.mObjectToWorld[0] }, float3{ instance.mObjectToWorld[1] }, float3{ instance.mObjectToWorld[2] } };
            const f32 winding{ glm::determinant( linear ) < 0.0f ? -1.0f : 1.0f };

            // An arena shape reads the mesh's own CPU streams; the GPU holds the same bytes.
            const auto *mesh{ sources[instanceIndex] };
            const auto *positions{ mesh ? mesh->GetAttributes().data() + mesh->GetOffsets()[as<usize>( MeshStream::Position )]
                                        : next.mAttributes.data() + instance.mStreams[0] };
            const auto *indices{ mesh ? mesh->GetIndices().data() : next.mIndices.data() + instance.mFirstIndex };

            const auto toWorld{ [&]( u32 vertex ) {
                float3 position{};
                std::memcpy( &position, positions + usize{ vertex } * kPositionStreamStride, sizeof( position ) );

                const float4 local{ position, 1.0f };
                return float3{ glm::dot( instance.mObjectToWorld[0], local ), glm::dot( instance.mObjectToWorld[1], local ),
                    glm::dot( instance.mObjectToWorld[2], local ) };
            } };

            const u32 nextOffset{ instanceIndex + 1 < next.mInstances.size() ? next.mInstances[instanceIndex + 1].mTriangleOffset : triangleCount };

            for ( u32 primitive{}; instance.mTriangleOffset + primitive < nextOffset; ++primitive ) {
                const u32 first{ primitive * kTriangleIndexCount };
                const auto a{ toWorld( indices[first] ) };
                const auto b{ toWorld( indices[first + 1] ) };
                const auto c{ toWorld( indices[first + 2] ) };
                const auto cross{ glm::cross( b - a, c - a ) };
                const f32 area{ 0.5f * glm::length( cross ) };

                if ( area <= 0.0f ) {
                    continue;
                }

                emitters.push_back( Emitter{
                    .mTriangle = instance.mTriangleOffset + primitive,
                    .mArea = area,
                    .mInstance = instanceIndex } );

                bounds.push_back( LightBounds{
                    .mMinimum = glm::min( a, glm::min( b, c ) ),
                    .mMaximum = glm::max( a, glm::max( b, c ) ),
                    .mPhi = radiance * area * kPi * ( twoSided ? 2.0f : 1.0f ),
                    .mDirection = glm::normalize( cross ) * winding,
                    .mCosThetaO = 1.0f,
                    .mCosThetaE = 0.0f,
                    .mTwoSided = twoSided } );
            }
        }

        return emitters;
    }

    auto RayTracingModule::BuildSceneLightTree( eastl::span<const Light> lights, eastl::span<Emitter> emitters,
        eastl::span<const LightBounds> emitterBounds ) -> LightTree {
        // Point and spot lights ( 12.6.1, PointLight / SpotLight::Bounds ): a box around the
        // emitting sphere, phi = 4 pi max( I ). Points emit everywhere ( theta_o = pi, theta_e = pi / 2 );
        // spots within their full-intensity cone, falling off over theta_e = theta_end - theta_start.
        // The engine's range window only lowers what a light delivers, so the bounds stay valid.
        eastl::vector<LightBounds> bounds{};
        eastl::vector<u32> payloads{};

        for ( u32 index{}; index < lights.size(); ++index ) {
            const auto &light{ lights[index] };
            const auto type{ static_cast<LightType>( static_cast<i32>( light.mPositionType.w ) ) };

            if ( type != LightType::ePoint && type != LightType::eSpot ) {
                continue;
            }

            const float3 color{ float3{ light.mColorIntensity } * light.mColorIntensity.w };
            const float3 center{ light.mPositionType };
            const f32 radius{ type == LightType::ePoint ? glm::max( light.mSpot.z, 0.0f ) : 0.0f };
            LightBounds lightBounds{
                .mMinimum = center - radius,
                .mMaximum = center + radius,
                .mPhi = 4.0f * kPi * glm::max( color.x, glm::max( color.y, color.z ) ),
                .mDirection = float3{ 0.0f, 0.0f, 1.0f },
                .mCosThetaO = -1.0f,
                .mCosThetaE = 0.0f,
            };

            if ( type == LightType::eSpot ) {
                const f32 cosStart{ glm::max( light.mSpot.x, light.mSpot.y ) };
                const f32 cosEnd{ glm::min( light.mSpot.x, light.mSpot.y ) };
                lightBounds.mDirection = glm::normalize( float3{ light.mDirectionRadius } );
                lightBounds.mCosThetaO = cosStart;
                lightBounds.mCosThetaE = std::cos( std::acos( glm::clamp( cosEnd, -1.0f, 1.0f ) ) - std::acos( glm::clamp( cosStart, -1.0f, 1.0f ) ) );
            }

            bounds.push_back( lightBounds );
            payloads.push_back( index );
        }

        const auto firstEmitter{ bounds.size() };

        for ( u32 index{}; index < emitters.size(); ++index ) {
            bounds.push_back( emitterBounds[index] );
            payloads.push_back( kLightTreeEmitterBit | index );
        }

        auto tree{ BuildLightTree( bounds, payloads ) };

        for ( u32 index{}; index < emitters.size(); ++index ) {
            emitters[index].mBitTrail = tree.mBitTrails.empty() ? 0u : tree.mBitTrails[firstEmitter + index];
        }

        return tree;
    }

    auto RayTracingModule::AppendLightTree( GeometryData &next, const LightTree &tree ) -> void {
        next.mLightTree = 0;

        if ( tree.mNodes.empty() ) {
            return;
        }

        // Node loads are 16-byte aligned.
        next.mSceneData.resize( ( next.mSceneData.size() + 15 ) & ~usize{ 15 } );
        next.mLightTree = as<u32>( next.mSceneData.size() );
        AppendSceneBytes( next.mSceneData, &tree.mHeader, sizeof( tree.mHeader ) );
        AppendSceneBytes( next.mSceneData, tree.mNodes.data(), tree.mNodes.size() * sizeof( LightTreeNode ) );
    }

    auto RayTracingModule::PackSceneData( GeometryData &next, const SceneInputs &inputs, eastl::span<Material> materials,
        eastl::span<const Emitter> emitters ) -> void {
        const auto lights{ eastl::span<const Light>{ inputs.mLights } };
        const auto lightOffset{ sizeof( SceneHeader ) + materials.size_bytes() };
        const auto emitterOffset{ lightOffset + lights.size_bytes() };

        // Profiles belong to the material upload, so camera motion never rebuilds diffusion tables.
        // Each subsurface material's record: its RGB profile, then its spectral table ( PathTracing_Bssrdf ).
        eastl::vector<material::BssrdfRecord> profiles{};
        const auto profileBase{ emitterOffset + emitters.size() * sizeof( Emitter ) };
        // OpenPBR's subsurface colour is the albedo the surface shows; the profile is built for the
        // single-scattering albedo that diffuses to it, in optical units the shader scales by the
        // mean free path ( mSubsurfaceRadius ).
        for ( auto &record: materials ) {
            if ( record.mFlags.x == kHairMaterialModel || ( record.mFlags.w & material::kOpenPbrFeatureSubsurface ) == 0 ) {
                continue;
            }

            const auto anisotropy{ record.mSubsurfaceRadius.w };
            const auto ior{ record.mSurface.z };
            const auto rho{ material::GetSingleScatteringAlbedo( float3{ record.mSubsurfaceColorWeight }, anisotropy, ior ) };
            record.mFlags.z = as<u32>( profileBase + profiles.size() * sizeof( material::BssrdfRecord ) );
            profiles.push_back( material::BssrdfRecord{
                .mRgb = material::BuildBssrdfProfile( rho, anisotropy, ior ),
                .mSpectral = material::BuildSpectralBssrdfTable( anisotropy, ior ),
            } );
        }

        // IES profiles follow the BSSRDF profiles, each light's index becoming its byte offset; the
        // instance records follow them, rounded up to 16 bytes for float4 loads.
        const auto profileBytes{ profiles.size() * sizeof( material::BssrdfRecord ) };
        const auto lightProfileBase{ ( profileBase + profileBytes + 15 ) & ~usize{ 15 } };
        constexpr usize kLightProfileBytes{ kIesSampleCount * sizeof( f32 ) };
        eastl::vector<Light> packedLights{ lights.begin(), lights.end() };

        for ( auto &light: packedLights ) {
            if ( const auto index{ std::bit_cast<u32>( light.mProfileTangent.w ) }; index != 0 ) {
                light.mProfileTangent.w = std::bit_cast<f32>( as<u32>( lightProfileBase + ( index - 1 ) * kLightProfileBytes ) );
            }
        }

        const auto lightProfileBytes{ inputs.mLightProfiles.size() * kLightProfileBytes };
        const auto instanceOffset{ ( lightProfileBase + lightProfileBytes + 15 ) & ~usize{ 15 } };

        // Matches SceneRecord and the byte offsets consumed by the Slang shaders.
        const SceneHeader header{
            .mMaterialCount = as<u32>( materials.size() ),
            .mLightCount = as<u32>( lights.size() ),
            .mEmitterCount = as<u32>( emitters.size() ),
            .mLightOffset = as<u32>( lightOffset ),
            .mEmitterOffset = as<u32>( emitterOffset ),
            .mEnvironmentIndex = inputs.mEnvironmentIndex,
            .mFaceOffset = inputs.mEnvironmentFaceBase,
            .mHasFaces = as<u32>( inputs.mCubeEnvironment ),
            .mInstanceOffset = as<u32>( instanceOffset ),
            .mInstanceCount = as<u32>( next.mInstances.size() ),
            .mDirectionalLightCount = as<u32>( eastl::count_if( lights.begin(), lights.end(), []( const Light &light ) {
                return light.mPositionType.w == as<f32>( LightType::eDirectional );
            } ) ),
        };

        for ( const auto* graph: inputs.mGraphPrograms ) {
            next.mGraphPrograms.push_back( *graph );
        }

        next.mLightCount = header.mLightCount;
        next.mPathFeatures = GetScenePathFeatures( materials, inputs.mSurfaces );

        AppendSceneBytes( next.mSceneData, &header, sizeof( header ) );
        AppendSceneBytes( next.mSceneData, materials.data(), materials.size_bytes() );
        AppendSceneBytes( next.mSceneData, packedLights.data(), packedLights.size() * sizeof( Light ) );
        AppendSceneBytes( next.mSceneData, emitters.data(), emitters.size_bytes() );
        AppendSceneBytes( next.mSceneData, profiles.data(), profileBytes );
        next.mSceneData.resize( lightProfileBase );
        for ( const auto *profile: inputs.mLightProfiles ) {
            AppendSceneBytes( next.mSceneData, profile->mValues.data(), kLightProfileBytes );
        }

        next.mSceneData.resize( instanceOffset );
        AppendSceneBytes( next.mSceneData, next.mInstances.data(), next.mInstances.size() * sizeof( WorldRayTracingData::Instance ) );
    }

}// namespace mikoto::renderer
