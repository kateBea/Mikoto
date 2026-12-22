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

// World-side scene geometry: ECS extraction driven by GeometryChanges, stable instance
// and material slots, deformation jobs and the camera/light draw tables.
//
// The steady state is event driven. A frame without edits costs one revision compare
// per live material and one visit per dynamic instance (skinned, simulated, video,
// capture); static instances are never touched. Foliage wind is sampled on the GPU.

#include <cstring>
#include <utility>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <EASTL/span.h>

#include <glm/glm.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/Utility.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryScene.hh>

#include <Scene/Components/TextureCapture.hh>
#include <Scene/Components/VideoScreen.hh>
#include <Scene/Component.hh>
#include <Scene/Components/DecalComponent.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    using namespace core;

    static constexpr u32 kTriangleCorners{ 3 };
    static constexpr u32 kWordsPerFloat4{ 4 };         // u32 words per simulated position
    static constexpr usize kSimulationSlackFactor{ 2 };// repack once released regions outweigh live ones
    static constexpr usize kPaletteSlackFactor{ 2 };   // the same for palette ranges

    // Independent implementation of the discrete near/far Gaussian model described at:
    // https://bentobaux.github.io/posts/separable-subsurface-scattering-in-unity-6/
    // Underlying separable model: https://iryoku.com/separable-sss/
    //
    //   w( x ) = b G( x, s_near ) + ( 1 - b ) G( x, s_far ),   G( x, s ) = exp( -x^2 / 2 s^2 ) / s
    //
    // sampled at taps 0, -1, +1, -2, +2, ... and normalized per channel.
    MKT_NODISCARD static auto BuildSubsurfaceKernel( const material::SubsurfaceSettings &settings ) -> material::SubsurfaceKernel {
        material::SubsurfaceKernel result{};
        const i32 count{ eastl::clamp( settings.mSamples, 7, 65 ) | 1 };

        // Zero radius is exactly the identity filter, without numerical tails.
        if ( settings.mScatterScale <= 0 ) {
            result.mSamples[0] = float4{ 1, 1, 1, 0 };
            return result;
        }

        const f32 spread{ settings.mScatterScale * 2.0f };
        const auto nearSigma{ glm::max( settings.mNear * spread, float3{ 0.01f } ) };
        const auto farSigma{ glm::max( settings.mFar * spread, float3{ 0.01f } ) };
        const f32 blend{ glm::clamp( settings.mNearWeight, 0.0f, 1.0f ) };
        float3 total{};

        for ( i32 tap{}; tap < count; ++tap ) {
            const i32 offset{ tap == 0 ? 0 : ( tap % 2 ? -( tap + 1 ) / 2 : tap / 2 ) };
            auto &sample{ result.mSamples[tap] };
            sample.w = as<f32>( offset );

            for ( i32 channel{}; channel < 3; ++channel ) {
                const auto gaussian{ [&]( f32 sigma ) {
                    const f32 x{ sample.w / sigma };
                    return glm::exp( -0.5f * x * x ) / sigma;
                } };

                sample[channel] = blend * gaussian( nearSigma[channel] ) + ( 1.0f - blend ) * gaussian( farSigma[channel] );
                total[channel] += sample[channel];
            }
        }

        for ( i32 tap{}; tap < count; ++tap ) {
            for ( i32 channel{}; channel < 3; ++channel ) {
                result.mSamples[tap][channel] /= total[channel];
            }
        }

        return result;
    }

    static auto GetRecordDescription( eastl::string_view name ) -> rhi::BufferCreateDescription {
        return rhi::BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( 65'536 )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetCpuAccessType( rhi::AccessType::eRead );
    }

    static auto CreateComputePipeline( FrameGraph &graph, eastl::string_view name, eastl::string_view shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    template<typename T>
    static auto MarkAll( eastl::vector<u32> &dirty, const eastl::vector<T> &values ) -> void {
        dirty.resize( values.size() );

        for ( u32 index{}; index < values.size(); ++index ) {
            dirty[index] = index;
        }
    }

    // Copies sorted runs of dirty rows, then clears the list.
    template<typename T>
    static auto UploadRuns( TransferContext &context, FGBufferHandle buffer, eastl::vector<u32> &dirty, const eastl::vector<T> &values ) -> void {
        eastl::sort( dirty.begin(), dirty.end() );
        dirty.erase( eastl::unique( dirty.begin(), dirty.end() ), dirty.end() );

        for ( usize first{}; first < dirty.size(); ) {
            usize count{ 1 };

            while ( first + count < dirty.size() && dirty[first + count] == dirty[first] + count ) {
                ++count;
            }

            if ( dirty[first] < values.size() ) {
                const auto rows{ eastl::min<usize>( count, values.size() - dirty[first] ) };
                context.Upload( buffer, usize{ dirty[first] } * sizeof( T ), values.data() + dirty[first], rows * sizeof( T ) );
            }

            first += count;
        }

        dirty.clear();
    }

    static auto GetClass( material::AlphaMode mode ) -> u32 {
        switch ( mode ) {
            case material::AlphaMode::eMask:
                return as<u32>( GeometryClass::eMask );
            case material::AlphaMode::eBlend:
                return as<u32>( GeometryClass::eBlend );
            default:
                return as<u32>( GeometryClass::eOpaque );
        }
    }

    // ------------------------------------------------------------------------------------
    // SceneGeometryCache
    // ------------------------------------------------------------------------------------

    auto SceneGeometryCache::InvalidateMembership( entt::entity entity ) -> void {
        BumpRevision();
        const auto index{ entt::to_entity( entity ) };

        if ( index < mEntries.size() && mEntries[index].mEntity == entity ) {
            // Release mesh/model pins now. Keep the derived revision monotonic: another
            // renderer may still hold a record uploaded with the same revision value.
            const auto revision{ mEntries[index].mRevision };
            mEntries[index] = { .mRevision = revision };
        }
    }

    auto SceneGeometryCache::Resolve( entt::entity entity ) -> Entry & {
        const auto index{ entt::to_entity( entity ) };

        if ( index >= mEntries.size() ) {
            mEntries.resize( usize{ index } + 1 );
        }

        auto &entry{ mEntries[index] };

        if ( entry.mEntity != entity ) {
            const auto revision{ entry.mRevision };
            entry = { .mEntity = entity, .mRevision = revision };
        }

        return entry;
    }

    // ------------------------------------------------------------------------------------
    // GeometryWorld: preparation
    // ------------------------------------------------------------------------------------

    GeometryWorld::GeometryWorld() {
        mInstanceStorage->mDescription = GetRecordDescription( "GeometryInstances" );
        mTransformStorage->mDescription = GetRecordDescription( "GeometryTransforms" );
        mMaterialDeformStorage->mDescription = GetRecordDescription( "GeometryMaterialDeforms" );
        mSubsurfaceStorage->mDescription = GetRecordDescription( "GeometrySubsurfaceKernels" );
        mPaletteStorage->mDescription = GetRecordDescription( "GeometryPalettes" );
        mDeformationStorage->mDescription = GetRecordDescription( "GeometryDeformationCache" );
        mSimulationStorage->mDescription = GetRecordDescription( "GeometrySimulation" );
        mWindStorage->mDescription = GetRecordDescription( "GeometryWind" );
        mWindListStorage->mDescription = GetRecordDescription( "GeometryWindInstances" );
        mWindFieldStorage->mDescription = GetRecordDescription( "GeometryWindField" );
        mCameraDrawStorage->mDescription = GetRecordDescription( "GeometryCameraDraws" );
        mLightDrawStorage->mDescription = GetRecordDescription( "GeometryLightDraws" );
    }

    auto GeometryWorld::Clear() -> void {
        for ( u32 slot{}; slot < mInstances.size(); ++slot ) {
            if ( mInstances[slot].mEntity != entt::null && mSharedCache ) {
                mSharedCache->InvalidateMembership( mInstances[slot].mEntity );
            }
        }

        mInstances.clear();
        mRecords.clear();
        mTransforms.clear();
        mEntitySlots.clear();
        mFreeInstances.clear();
        mLiveInstances.clear();
        mDynamicInstances.clear();
        mQueued.clear();
        mQueuedFlags.clear();
        mMaterials.clear();
        mMaterialDeforms.clear();
        mSubsurfaceKernels.clear();
        mMaterialSlots.clear();
        mVideoMaterialSlots.clear();
        mFreeMaterials.clear();
        mPalettes.clear();
        mPaletteData.clear();
        mPaletteSlots.clear();
        mFreePalettes.clear();
        mDirtyPalettes.clear();
        mPaletteLiveMatrices = 0;
        mPalettesMoved = false;
        mPaletteUploadAll = true;
        mJobs.clear();
        mJobSlots.clear();
        mSimulations.clear();
        mFreeSimulations.clear();
        mSimulationData.clear();
        mDirtySimulations.clear();
        mSimulationLiveWords = 0;
        mSimulationUploadAll = true;
        mWindInstances.clear();
        mCameraDraws = {};
        mLightDraws = {};
        mArena.Clear();
        mDeformationFloat4s = 0;
        mRebuild = true;
        mMembershipDirty = true;
        mDrawTablesDirty = true;
        mWindListDirty = true;
        ++mMaterialRevision;
        ++mContentRevision;
    }

    auto GeometryWorld::Invalidate() -> void {
        mRebuild = true;
        mPreparedWorldRevision = ~u64{};
    }

    auto GeometryWorld::Prepare( FGResourcePreparationContext &context, const GeometrySceneInfo &info,
        const scene::World *world, const GeometryWorldSettings &settings ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( world != mPreparedWorld ) {
            Clear();
            mPreparedWorld = world;
            mChangesCursor = {};
            mPreparedWorldRevision = ~u64{};
        }

        bool changed{};

        if ( world ) {
            // Several renderers can show one world: the first to prepare after a world
            // change does the work, the rest find nothing new.
            const auto &changes{ world->GetGeometryChanges() };
            bool reset{};
            const auto pending{ changes->GetChangesSince( mChangesCursor, reset ) };
            mRebuild |= reset;

            for ( const auto &change: pending ) {
                mRebuild |= change.mMembership;
                Queue( change.mEntity );
            }

            mChangesCursor = changes->GetRevision();

            // Material edits do not notify geometry changes: compare unique sources.
            for ( u32 slot{}; slot < mMaterials.size(); ++slot ) {
                const auto &material{ mMaterials[slot] };

                if ( material.mSurface && material.mRevision != material.mSurface->GetRevision() ) {
                    mRebuild |= RefreshMaterial( slot );
                    changed = true;
                }
            }

            if ( mPreparedWorldRevision != world->GetRevision() ) {
                mPreparedWorldRevision = world->GetRevision();

                for ( const auto slot: mDynamicInstances ) {
                    Queue( mInstances[slot].mEntity );
                }
            }
        }

        changed |= mRebuild || !mQueued.empty();

        if ( !changed && !mArena.IsUploadPending() ) {
            return;
        }

        ++mPreparationRevision;

        const bool rebuilt{ world && mRebuild };

        if ( rebuilt ) {
            RebuildMembership( *world );
        }
        else if ( world ) {
            // Queued entities may have been destroyed: ProcessEntity validates them.
            for ( const auto entity: mQueued ) {
                ProcessEntity( *world, entity );
            }
        }

        for ( const auto entity: mQueued ) {
            mQueuedFlags[entt::to_entity( entity )] = entt::null;
        }

        mQueued.clear();
        mRebuild = false;

        // Residency follows membership: a mesh stays resident while any instance draws it.
        for ( u32 mesh{}; mesh < mMeshUsers.size(); ++mesh ) {
            if ( mMeshUsers[mesh] != 0 ) {
                mArena.Touch( mesh, mPreparationRevision );
            }
        }

        mArena.CollectUnused( mPreparationRevision );
        const bool moved{ mArena.Prepare( context, info ) };
        mDrawTablesDirty |= moved || mMembershipDirty;

        CompactSimulations();
        CompactPalettes();
        ScheduleJobs( rebuilt );

        if ( mDrawTablesDirty ) {
            BuildDrawTables();
            ++mMembershipRevision;
        }

        mMembershipDirty = false;

        // Size every table; replacement storage holds nothing, so rewrite it all.
        const auto ensure{ [&]( FGBufferHandle handle, usize bytes ) {
            return handle.mHandle && context.EnsureBufferCapacity( handle, eastl::max<usize>( bytes, 16 ) );
        } };

        if ( ensure( info.mInstanceBuffer, mRecords.size() * sizeof( GeometryInstanceRecord ) ) ) {
            MarkAll( mDirtyRecords, mRecords );
        }

        if ( ensure( info.mTransformBuffer, mTransforms.size() * sizeof( mTransforms[0] ) ) ) {
            MarkAll( mDirtyTransforms, mTransforms );
        }

        if ( ensure( info.mMaterialDeformBuffer, mMaterialDeforms.size() * sizeof( GeometryMaterialDeform ) ) ) {
            MarkAll( mDirtyMaterialDeforms, mMaterialDeforms );
        }

        if ( ensure( info.mSubsurfaceBuffer, mSubsurfaceKernels.size() * sizeof( material::SubsurfaceKernel ) ) ) {
            MarkAll( mDirtySubsurface, mSubsurfaceKernels );
        }

        mPaletteUploadAll |= ensure( info.mPaletteBuffer, mPaletteData.size() * sizeof( float4x4 ) );

        if ( ensure( info.mDeformationBuffer, usize{ mDeformationFloat4s } * sizeof( float4 ) ) ) {
            for ( auto &job: mJobs ) {
                job.mDeformedRevision = ~job.mInputRevision;
            }
        }

        mSimulationUploadAll |= ensure( info.mSimulationBuffer, mSimulationData.size() * sizeof( u32 ) );

        ensure( info.mWindBuffer, mWindInstances.size() * sizeof( float4 ) );
        mWindListDirty |= ensure( info.mWindListBuffer, mWindInstances.size() * sizeof( u32 ) );
        ensure( info.mWindFieldBuffer, scene::kWindFieldBytes );
        mDrawTablesDirty |= ensure( info.mCameraDrawBuffer, mCameraDraws.mDraws.size() * sizeof( GeometryDrawRecord ) );
        mDrawTablesDirty |= ensure( info.mLightDrawBuffer, mLightDraws.mDraws.size() * sizeof( GeometryDrawRecord ) );

        ++mContentRevision;
    }

    auto GeometryWorld::Queue( entt::entity entity ) -> void {
        const auto index{ entt::to_entity( entity ) };

        if ( index >= mQueuedFlags.size() ) {
            mQueuedFlags.resize( usize{ index } + 1, entt::null );
        }

        if ( mQueuedFlags[index] != entity ) {
            mQueuedFlags[index] = entity;
            mQueued.push_back( entity );
        }
    }

    auto GeometryWorld::RebuildMembership( const scene::World &world ) -> void {
        MKT_PROFILE_NAMED( "GeometryMembershipRebuild" );

        const auto &registry{ world.GetRegistry() };
        const auto renderables{ registry.view<scene::TagComponent, scene::TransformComponent, scene::MaterialComponent, scene::MeshComponent>() };

        for ( const auto [entity, tag, transform, material, mesh]: renderables.each() ) {
            if ( !mesh.HasMesh() ) {
                // Residency can release a mesh without removing its component.
                mSharedCache->InvalidateMembership( entity );
                continue;
            }

            ProcessEntity( world, entity );
        }

        RetireUnused();
        mMembershipDirty = true;
    }

    auto GeometryWorld::ResolveInstance( entt::entity entity ) -> u32 {
        const auto index{ entt::to_entity( entity ) };

        if ( index >= mEntitySlots.size() ) {
            mEntitySlots.resize( usize{ index } + 1, kGeometryInvalidIndex );
        }

        auto slot{ mEntitySlots[index] };

        // A recycled entity index gets a fresh record even if it reuses the slot.
        if ( slot != kGeometryInvalidIndex && mInstances[slot].mEntity == entity ) {
            return slot;
        }

        if ( slot != kGeometryInvalidIndex ) {
            ReleaseInstance( slot );
        }

        if ( !mFreeInstances.empty() ) {
            slot = mFreeInstances.back();
            mFreeInstances.pop_back();
        }
        else {
            slot = as<u32>( mInstances.size() );

            if ( slot >= kGeometryMaxInstances ) {
                MKT_THROW_RUNTIME_ERROR( "Scene geometry exceeds the renderable instance capacity." );
            }

            mInstances.emplace_back();
            mRecords.emplace_back();
            mTransforms.emplace_back();
        }

        mInstances[slot] = InstanceSlot{ .mEntity = entity };
        mRecords[slot] = {};
        mEntitySlots[index] = slot;
        mMembershipDirty = true;

        return slot;
    }

    auto GeometryWorld::ReleaseInstance( u32 slot ) -> void {
        auto &instance{ mInstances[slot] };
        const auto index{ entt::to_entity( instance.mEntity ) };

        if ( index < mEntitySlots.size() && mEntitySlots[index] == slot ) {
            mEntitySlots[index] = kGeometryInvalidIndex;
        }

        ReleaseSimulation( slot );
        instance = {};
        mRecords[slot] = {};
        mDirtyRecords.push_back( slot );
        mFreeInstances.push_back( slot );
        mMembershipDirty = true;
    }

    auto GeometryWorld::ProcessEntity( const scene::World &world, entt::entity entity ) -> void {
        const auto &registry{ world.GetRegistry() };

        if ( !registry.valid( entity ) || !registry.all_of<scene::TagComponent, scene::TransformComponent,
                 scene::MaterialComponent, scene::MeshComponent>( entity ) ) {
            return;
        }

        auto [tag, transform, materialComponent, meshComponent]{
            registry.get<scene::TagComponent, scene::TransformComponent, scene::MaterialComponent, scene::MeshComponent>( entity ) };

        if ( !tag.IsActive() || !meshComponent.HasMesh() || !materialComponent.HasMaterial() ) {
            return;
        }

        const auto *node{ meshComponent.GetMesh() };
        const auto *surface{ registry.try_get<scene::DeformedMeshComponent>( entity ) };
        const auto &renderData{ node->GetRenderData() };

        if ( !renderData ) {
            MKT_THROW_RUNTIME_ERROR( "Mesh is missing packed render attributes. Create it through MeshFactory." );
        }

        const auto slot{ ResolveInstance( entity ) };
        auto &instance{ mInstances[slot] };
        instance.mLastSeen = mPreparationRevision;

        // Mesh residency.
        const auto mesh{ mArena.Acquire( renderData ) };
        mArena.Touch( mesh, mPreparationRevision );

        if ( instance.mMesh != mesh ) {
            instance.mMesh = mesh;
            mMembershipDirty = true;
        }

        // Simulated surfaces ( cloth, soft bodies ) draw the shared rest mesh through the
        // deformation cache; only their positions are uploaded.
        u32 simulation{ kGeometryInvalidIndex };

        if ( surface && surface->mRevision != 0 && !renderData->IsSkinned() ) {
            simulation = ResolveSimulation( slot, *surface );
        }
        else {
            ReleaseSimulation( slot );
        }

        const bool simulated{ simulation != kGeometryInvalidIndex };

        // Skinning palette.
        u32 palette{ kGeometryInvalidIndex };

        if ( const auto *skinned{ registry.try_get<scene::SkinnedMeshRenderer>( entity ) }; skinned && renderData->IsSkinned() ) {
            palette = ResolvePalette( world.GetAnimation(), skinned->GetAnimatorID(), *node, meshComponent.GetModel() );
        }

        // World transform and bounds, shared with other renderers through the scene cache.
        auto &derived{ mSharedCache->Resolve( entity ) };
        const bool posed{ palette != kGeometryInvalidIndex };

        const auto meshRevision{ simulated ? surface->mRevision : renderData->GetRevision() };

        if ( derived.mRevision == 0 || derived.mWorldRevision != transform.GetWorldRevision() || derived.mMesh != renderData ||
             derived.mMeshRevision != meshRevision || derived.mNode != node || derived.mPosed != posed || derived.mSimulated != simulated ) {
            ++derived.mRevision;
            derived.mWorldRevision = transform.GetWorldRevision();
            derived.mMesh = renderData;
            derived.mMeshRevision = meshRevision;
            derived.mModel = meshComponent.GetModel();
            derived.mNode = node;
            derived.mPosed = posed;
            derived.mSimulated = simulated;

            // Simulated bounds come with the published pose, so culling follows the surface.
            const float4x4 bindPose{ posed ? float4x4{ 1.0f } : node->GetSkinBinding().mBindPoseTransform };
            const auto center{ simulated ? surface->mBoundsCenter : renderData->GetSortCenter() };
            derived.mTransform = transform.GetWorldTransform() * bindPose;
            derived.mMirrored = glm::determinant( glm::mat3{ derived.mTransform } ) < 0.0f;
            derived.mCenter = float3{ derived.mTransform * float4{ center, 1.0f } };

            const auto extent{ simulated ? surface->mBoundsExtent : renderData->GetBoundsExtent() };
            derived.mExtent = glm::abs( float3{ derived.mTransform[0] } ) * extent.x + glm::abs( float3{ derived.mTransform[1] } ) * extent.y +
                              glm::abs( float3{ derived.mTransform[2] } ) * extent.z;
        }

        // Presentations override the authored material: a capture replaces it, a video goes on top.
        const auto *video{ registry.try_get<scene::VideoScreen>( entity ) };
        const auto *capture{ registry.try_get<scene::TextureCapture>( entity ) };
        const auto capturedMaterial{ capture ? capture->GetMaterial() : material::MaterialHandle{} };
        const bool videoShown{ !capturedMaterial && video && video->GetPlayer() };

        const auto materialSlot{ videoShown ? ResolveVideoMaterial( materialComponent.GetMaterialReference(), *video )
                                            : ResolveMaterial( capturedMaterial ? capturedMaterial : materialComponent.GetMaterialReference() ) };

        if ( instance.mMaterial != materialSlot ) {
            const bool classChanged{ instance.mMaterial == kGeometryInvalidIndex ||
                                     mMaterials[instance.mMaterial].mClass != mMaterials[materialSlot].mClass ||
                                     mMaterials[instance.mMaterial].mWind != mMaterials[materialSlot].mWind };
            mMembershipDirty |= classChanged;
            instance.mMaterial = materialSlot;
        }

        const auto &material{ mMaterials[materialSlot] };

        // Deformation: the cache holds posed (and/or displaced) positions and normals.
        u32 job{ kGeometryInvalidIndex };

        if ( posed || material.mDisplacement || simulated ) {
            job = ResolveJob( mesh, palette, material.mDisplacement ? materialSlot : kGeometryInvalidIndex, simulation );
        }

        if ( instance.mPalette != palette || instance.mJob != job ) {
            mMembershipDirty = true;
        }

        instance.mPalette = palette;
        instance.mJob = job;

        instance.mObjectID = tag.GetGuid();
        instance.mActorStatic = tag.IsStatic();
        instance.mPickable = tag.IsPickable();

        // Automatic decal layers: the default layer for still meshes; none for skinned ones, on which
        // projected decals would swim as they deform. A mesh decal takes none.
        const auto decalLayers{ meshComponent.GetDecalLayers() };
        instance.mDecalLayers = decalLayers == scene::MeshComponent::kDecalLayersAutomatic ? ( meshComponent.IsSkinned() ? 0u : scene::kDecalLayerDefault )
                                                                                          : decalLayers & scene::kDecalLayersAll;

        // A mesh decal changes its draw class and leaves the light views; a DBuffer one leaves the
        // camera draws too: rebuild membership.
        const bool decalBuffer{ meshComponent.GetDecalMeshMode() == scene::MeshComponent::DecalMeshMode::eBuffer };

        if ( meshComponent.IsDecalMesh() != instance.mDecalMesh || decalBuffer != instance.mDecalBuffer ) {
            instance.mDecalMesh = meshComponent.IsDecalMesh();
            instance.mDecalBuffer = decalBuffer;
            mMembershipDirty = true;
        }

        instance.mDecalChannels = decalBuffer ? meshComponent.GetDecalMeshChannels() : 0u;

        if ( instance.mDecalMesh ) {
            instance.mDecalLayers = 0;
        }

        // Only these change without a geometry notification.
        const bool dynamic{ surface || posed || video || capture };

        if ( dynamic != instance.mDynamic ) {
            instance.mDynamic = dynamic;
            mMembershipDirty = true;
        }

        if ( derived.mRevision != instance.mDerivedRevision ) {
            const auto &m{ derived.mTransform };
            mTransforms[slot] = {
                float4{ m[0][0], m[1][0], m[2][0], m[3][0] },
                float4{ m[0][1], m[1][1], m[2][1], m[3][1] },
                float4{ m[0][2], m[1][2], m[2][2], m[3][2] },
            };
            mDirtyTransforms.push_back( slot );
            instance.mDerivedRevision = derived.mRevision;
        }

        WriteInstance( slot, derived );
    }

    auto GeometryWorld::WriteInstance( u32 slot, const SceneGeometryCache::Entry &derived ) -> void {
        const auto &instance{ mInstances[slot] };
        const auto &material{ mMaterials[instance.mMaterial] };
        const auto *mesh{ mArena.GetSource( instance.mMesh ) };
        const bool skinnedMesh{ mesh->IsSkinned() };
        const bool wind{ material.mWind && !skinnedMesh };
        const auto &transform{ derived.mTransform };
        const f32 scale{ glm::max( glm::length( float3{ transform[0] } ), glm::max( glm::length( float3{ transform[1] } ), glm::length( float3{ transform[2] } ) ) ) };

        // Foliage moves within a fixed envelope: widen the bounds once, cull every pose.
        float3 extent{ derived.mExtent };

        if ( wind ) {
            const auto &motion{ mMaterialDeforms[instance.mMaterial].mFoliageMotion };
            extent += float3{ ( motion.x * motion.y * 2.0f + motion.z * 2.0f + motion.w * 2.0f ) * scale };
        }

        // Bind-pose bounds do not contain arbitrary animation, displacement or projection.
        const bool affine{ transform[0].w == 0.0f && transform[1].w == 0.0f && transform[2].w == 0.0f && transform[3].w == 1.0f };
        const bool cullable{ affine && !skinnedMesh && !material.mDisplacement && extent.x >= 0 && extent.y >= 0 && extent.z >= 0 };
        const bool isStatic{ instance.mJob == kGeometryInvalidIndex && instance.mPalette == kGeometryInvalidIndex && !wind };

        // Mesh decals blend over the surface beneath them whatever their material's alpha mode.
        const u32 geometryClass{ instance.mDecalMesh ? as<u32>( GeometryClass::eBlend ) : material.mClass };

        u32 flags{ kGeometryLiveBit | material.mFaceFlags | ( geometryClass << kGeometryAlphaShift ) };
        flags |= instance.mDecalMesh ? kGeometryDecalMeshBit : 0u;
        flags |= instance.mDecalBuffer ? kGeometryDecalBufferBit : 0u;
        flags |= instance.mActorStatic ? kGeometryActorStaticBit : 0u;
        flags |= derived.mMirrored ? kGeometryMirroredBit : 0u;
        flags |= instance.mPickable ? 0u : kGeometryUnpickableBit;
        flags |= cullable ? kGeometryCullableBit : 0u;
        flags |= isStatic ? kGeometryStaticBit : 0u;
        flags |= wind ? kGeometryWindBit : 0u;
        // A DBuffer mesh decal receives no decals: the layer bits carry the channels it writes.
        const u32 decalBits{ instance.mDecalBuffer ? instance.mDecalChannels : instance.mDecalLayers };
        flags |= ( decalBits & kGeometryDecalLayerMask ) << kGeometryDecalLayerShift;

        auto &record{ mRecords[slot] };
        const auto previous{ record };

        record.mMesh = instance.mMesh;
        record.mMaterial = instance.mMaterial;
        record.mObjectID = instance.mObjectID;
        record.mFlags = flags;
        record.mPalette = GetPaletteReference( instance.mPalette );
        record.mDeformation = instance.mJob == kGeometryInvalidIndex ? 0u : mJobs[instance.mJob].mOffset + 1;
        record.mWind = instance.mWindSlot == kGeometryInvalidIndex ? 0u : instance.mWindSlot + 1;
        record.mCenter = derived.mCenter;
        record.mExtent = extent;
        record.mScale = scale;

        if ( std::memcmp( &record, &previous, sizeof( record ) ) != 0 ) {
            mDirtyRecords.push_back( slot );
        }
    }

    auto GeometryWorld::RetireUnused() -> void {
        for ( u32 slot{}; slot < mInstances.size(); ++slot ) {
            if ( mInstances[slot].mEntity != entt::null && mInstances[slot].mLastSeen != mPreparationRevision ) {
                ReleaseInstance( slot );
            }
        }

        for ( auto it{ mMaterialSlots.begin() }; it != mMaterialSlots.end(); ) {
            auto &material{ mMaterials[it->second] };

            if ( material.mLastSeen != mPreparationRevision ) {
                mFreeMaterials.push_back( it->second );
                material = {};
                it = mMaterialSlots.erase( it );
                ++mMaterialRevision;
            }
            else {
                ++it;
            }
        }

        for ( auto it{ mVideoMaterialSlots.begin() }; it != mVideoMaterialSlots.end(); ) {
            auto &material{ mMaterials[it->second] };

            if ( material.mLastSeen != mPreparationRevision ) {
                mFreeMaterials.push_back( it->second );
                material = {};
                it = mVideoMaterialSlots.erase( it );
                ++mMaterialRevision;
            }
            else {
                ++it;
            }
        }

        for ( auto it{ mPaletteSlots.begin() }; it != mPaletteSlots.end(); ) {
            if ( mPalettes[it->second].mLastSeen != mPreparationRevision ) {
                ReleasePaletteRange( mPalettes[it->second] );
                mPalettes[it->second] = {};
                mFreePalettes.push_back( it->second );
                it = mPaletteSlots.erase( it );
            }
            else {
                ++it;
            }
        }
    }

    // ------------------------------------------------------------------------------------
    // Materials
    // ------------------------------------------------------------------------------------

    auto GeometryWorld::AllocateMaterialSlot() -> u32 {
        if ( !mFreeMaterials.empty() ) {
            const auto slot{ mFreeMaterials.back() };
            mFreeMaterials.pop_back();
            return slot;
        }

        const auto slot{ as<u32>( mMaterials.size() ) };

        if ( slot >= kGeometryMaxMaterials ) {
            MKT_THROW_RUNTIME_ERROR( "Scene geometry exceeds the material capacity." );
        }

        mMaterials.emplace_back();
        mMaterialDeforms.emplace_back();
        mSubsurfaceKernels.emplace_back();
        return slot;
    }

    auto GeometryWorld::ResolveVideoMaterial( const material::MaterialHandle &source, const scene::VideoScreen &video ) -> u32 {
        const auto player{ video.GetPlayer() };
        auto [found, inserted]{ mVideoMaterialSlots.try_emplace( VideoMaterialKey{ source.GetPtr(), player.GetPtr() }, kGeometryInvalidIndex ) };

        if ( inserted ) {
            u32 slot{};

            try {
                slot = AllocateMaterialSlot();
            } catch ( ... ) {
                mVideoMaterialSlots.erase( found );
                throw;
            }

            mMaterials[slot] = MaterialSlot{
                .mSource = source,
                .mSurface = core::checked_cast<const material::SurfaceMaterial *>( source.GetPtr() ),
            };
            found->second = slot;
            RefreshMaterial( slot );
        }

        // Views pack the frame, brightness and fade every frame ( GeometryModule::ResolveMaterials ).
        auto &state{ mMaterials[found->second] };
        state.mVideoPlayer = player;
        state.mVideoMaterial = video.GetMaterial();
        state.mVideoFade = video.GetFade();
        state.mLastSeen = mPreparationRevision;
        return found->second;
    }

    auto GeometryWorld::ResolveMaterial( const material::MaterialHandle &source ) -> u32 {
        auto [found, inserted]{ mMaterialSlots.try_emplace( source.GetPtr(), kGeometryInvalidIndex ) };

        if ( inserted ) {
            u32 slot{};

            try {
                slot = AllocateMaterialSlot();
            } catch ( ... ) {
                mMaterialSlots.erase( found );
                throw;
            }

            mMaterials[slot] = MaterialSlot{
                .mSource = source,
                .mSurface = core::checked_cast<const material::SurfaceMaterial *>( source.GetPtr() ),
            };
            found->second = slot;
            RefreshMaterial( slot );
        }

        mMaterials[found->second].mLastSeen = mPreparationRevision;
        return found->second;
    }

    auto GeometryWorld::RefreshMaterial( u32 slot ) -> bool {
        auto &state{ mMaterials[slot] };
        const auto &surface{ *state.mSurface };
        const auto previousClass{ state.mClass };
        const auto previousFaces{ state.mFaceFlags };
        const bool previousWind{ state.mWind };
        const bool previousDisplacement{ state.mDisplacement };

        const auto parameters{ PackMaterialInfo( surface ) };
        const auto model{ surface.GetModel() };
        const bool stylized{ model == material::SurfaceModel::eToon || model == material::SurfaceModel::eCell };

        state.mParameters = parameters;
        state.mRevision = surface.GetRevision();
        state.mClass = GetClass( surface.GetAlphaMode() );
        state.mFaceFlags = surface.IsDoubleSided() ? kGeometryDoubleSidedBit : 0u;
        state.mHasContours = stylized && surface.GetShading().mContourWidth > 0 && surface.GetAlphaMode() == material::AlphaMode::eOpaque;
        state.mAfterDepthOfField = surface.IsTransparent() && surface.IsDrawnAfterDepthOfField();
        state.mHasGraph = !surface.GetGraph()->GetProgram().mInstructions.empty();
        state.mWind = surface.GetFoliageWind().mEnabled;
        state.mDisplacement = surface.GetHeightMapping().mMode == material::HeightMappingMode::eDisplacement &&
                              !surface.GetTexturePath( material::MapType::eHeight ).IsEmpty() && surface.IsTextureUsed( material::MapType::eHeight );
        state.mSubsurface = model == material::SurfaceModel::eOpenPbr && ( surface.GetFeatures() & material::kOpenPbrFeatureSubsurface ) != 0;

        // Opacity graphs reading normals, tangents or vertex colour need full streams in depth passes.
        const auto &program{ surface.GetGraph()->GetProgram() };
        constexpr auto opacity{ 1u << as<u32>( material::MaterialGraphOutput::eOpacity ) };

        if ( program.ReadsInput( material::graph::MaterialInput::eWorldNormal, opacity ) ||
             program.ReadsInput( material::graph::MaterialInput::eVertexColor, opacity ) ||
             program.ReadsInput( material::graph::MaterialInput::eTangent, opacity ) ) {
            state.mFaceFlags |= kGeometryCoverageAttributesBit;
        }

        const auto &foliage{ surface.GetFoliageWind() };
        mMaterialDeforms[slot] = GeometryMaterialDeform{
            .mFoliageMotion = { glm::clamp( foliage.mHeight, .01f, 100.0f ), glm::clamp( foliage.mTrunkBend, 0.0f, .25f ),
                glm::clamp( foliage.mBranchMotion, 0.0f, 2.0f ), glm::clamp( foliage.mLeafFlutter, 0.0f, .5f ) },
            .mFoliageShape = { foliage.mRootHeight, glm::clamp( foliage.mFrequency, 0.0f, 10.0f ), 0.0f, 0.0f },
        };
        mDirtyMaterialDeforms.push_back( slot );

        if ( state.mSubsurface ) {
            mSubsurfaceKernels[slot] = BuildSubsurfaceKernel( surface.GetSubsurface() );
            mDirtySubsurface.push_back( slot );
        }

        // Displacement output depends on the material: re-run its jobs.
        for ( auto &job: mJobs ) {
            if ( job.mMaterial == slot ) {
                job.mInputRevision = ~job.mDeformedRevision;
            }
        }

        ++mMaterialRevision;

        // Classification edits change draw tables and instance flags: rebuild membership.
        return previousClass != state.mClass || previousFaces != state.mFaceFlags || previousWind != state.mWind ||
               previousDisplacement != state.mDisplacement;
    }

    // ------------------------------------------------------------------------------------
    // Deformation
    // ------------------------------------------------------------------------------------

    auto GeometryWorld::ResolvePalette( const animation::AnimationWorld &animations, u64 animatorID, const asset::MeshNode &node, core::RefConst<asset::Model> model ) -> u32 {
        const auto *animator{ animations.Find( animatorID ) };
        const auto &binding{ node.GetSkinBinding() };

        if ( !animator || binding.mJoints.empty() || animator->GetJointModelMatrices( binding.mRigIndex ).empty() ) {
            return kGeometryInvalidIndex;
        }

        auto [found, inserted]{ mPaletteSlots.try_emplace( eastl::make_pair( animatorID, &node ), kGeometryInvalidIndex ) };

        if ( inserted ) {
            u32 slot{};

            if ( !mFreePalettes.empty() ) {
                slot = mFreePalettes.back();
                mFreePalettes.pop_back();
            }
            else {
                slot = as<u32>( mPalettes.size() );
                mPalettes.emplace_back();
            }

            mPalettes[slot] = PaletteSlot{ .mAnimator = animatorID, .mNode = &node, .mModel = model };
            found->second = slot;
        }

        const auto slot{ found->second };
        auto &state{ mPalettes[slot] };
        const auto jointCount{ as<u32>( binding.mJoints.size() ) };

        // A new palette, or a skin whose joint list changed ( a reimport ), takes a range of its size.
        if ( state.mCount != jointCount ) {
            ReleasePaletteRange( state );
            AllocatePaletteRange( state, jointCount );
            state.mPoseRevision = ~u64{};
        }

        const auto revision{ animator->GetPoseRevision( binding.mRigIndex ) };

        if ( state.mPoseRevision != revision ) {
            const auto &pose{ animator->GetJointModelMatrices( binding.mRigIndex ) };
            state.mValid = animation::BuildSkinningPalette( binding, { pose.data(), pose.size() }, { mPaletteData.data() + state.mOffset, state.mCount } );
            state.mPoseRevision = revision;
            mDirtyPalettes.push_back( slot );

            // Jobs posed by this palette must run again.
            for ( auto &job: mJobs ) {
                if ( job.mPalette == slot ) {
                    job.mInputRevision = ~job.mDeformedRevision;
                }
            }
        }

        state.mLastSeen = mPreparationRevision;
        return state.mValid ? slot : kGeometryInvalidIndex;
    }

    auto GeometryWorld::GetPaletteReference( u32 palette ) const -> u32 {
        if ( palette == kGeometryInvalidIndex || mPalettes[palette].mOffset == kGeometryInvalidIndex ) {
            return 0u;
        }

        return mPalettes[palette].mOffset + 1;
    }

    auto GeometryWorld::AllocatePaletteRange( PaletteSlot &palette, u32 count ) -> void {
        // New ranges go at the end; released ones are reclaimed by CompactPalettes.
        palette.mOffset = as<u32>( mPaletteData.size() );
        palette.mCount = count;
        mPaletteData.resize( mPaletteData.size() + count, float4x4{ 1.0f } );
        mPaletteLiveMatrices += count;
        mPalettesMoved = true;
    }

    auto GeometryWorld::ReleasePaletteRange( PaletteSlot &palette ) -> void {
        if ( palette.mOffset == kGeometryInvalidIndex ) {
            return;
        }

        mPaletteLiveMatrices -= palette.mCount;
        palette.mOffset = kGeometryInvalidIndex;
        palette.mCount = 0;
    }

    auto GeometryWorld::CompactPalettes() -> void {
        // Released ranges leave holes; repack once they outweigh the live matrices. Cached
        // deformation outputs do not depend on where their palette lives, so no job re-runs;
        // the deformation pass reads each palette's place when it dispatches.
        if ( mPaletteData.size() > usize{ mPaletteLiveMatrices } * kPaletteSlackFactor ) {
            eastl::vector<float4x4> packed{};
            packed.reserve( mPaletteLiveMatrices );

            for ( auto &palette: mPalettes ) {
                if ( palette.mOffset == kGeometryInvalidIndex ) {
                    continue;
                }

                const auto first{ mPaletteData.begin() + palette.mOffset };
                palette.mOffset = as<u32>( packed.size() );
                packed.insert( packed.end(), first, first + palette.mCount );
            }

            mPaletteData = eastl::move( packed );
            mPalettesMoved = true;
        }

        if ( !mPalettesMoved ) {
            return;
        }

        // Instance records carry their palette's place for vertex skinning.
        for ( u32 slot{}; slot < mInstances.size(); ++slot ) {
            const auto &instance{ mInstances[slot] };

            if ( instance.mEntity == entt::null || instance.mPalette == kGeometryInvalidIndex ) {
                continue;
            }

            const auto reference{ GetPaletteReference( instance.mPalette ) };

            if ( mRecords[slot].mPalette != reference ) {
                mRecords[slot].mPalette = reference;
                mDirtyRecords.push_back( slot );
            }
        }

        mPalettesMoved = false;
        mPaletteUploadAll = true;
    }

    auto GeometryWorld::UploadPalettes( TransferContext &context, FGBufferHandle buffer ) -> void {
        // Everything after a layout change, otherwise the ranges of the new poses only.
        if ( mPaletteUploadAll ) {
            if ( !mPaletteData.empty() ) {
                context.Upload( buffer, 0, mPaletteData.data(), mPaletteData.size() * sizeof( float4x4 ) );
            }

            mPaletteUploadAll = false;
            mDirtyPalettes.clear();
            return;
        }

        eastl::sort( mDirtyPalettes.begin(), mDirtyPalettes.end() );
        mDirtyPalettes.erase( eastl::unique( mDirtyPalettes.begin(), mDirtyPalettes.end() ), mDirtyPalettes.end() );

        for ( const auto slot: mDirtyPalettes ) {
            const auto &palette{ mPalettes[slot] };

            if ( palette.mOffset != kGeometryInvalidIndex ) {
                context.Upload( buffer, usize{ palette.mOffset } * sizeof( float4x4 ), mPaletteData.data() + palette.mOffset,
                    usize{ palette.mCount } * sizeof( float4x4 ) );
            }
        }

        mDirtyPalettes.clear();
    }

    auto GeometryWorld::ResolveJob( u32 mesh, u32 palette, u32 material, u32 simulation ) -> u32 {
        const JobKey key{ .mMesh = mesh, .mPalette = palette, .mMaterial = material, .mSimulation = simulation };
        auto [found, inserted]{ mJobSlots.try_emplace( key, as<u32>( mJobs.size() ) ) };

        if ( inserted ) {
            mJobs.push_back( DeformationJob{
                .mMesh = mesh,
                .mPalette = palette,
                .mMaterial = material,
                .mSimulation = simulation,
                .mVertexCount = mArena.GetRecord( mesh ).mVertexCount,
                .mOffset = kGeometryInvalidIndex,
            } );
        }

        mJobs[found->second].mLastSeen = mPreparationRevision;
        return found->second;
    }

    // Vertex -> triangle adjacency in compressed rows: entries offsets[ v ] .. offsets[ v + 1 ]
    // of triangles name every triangle using v, one entry per corner.
    static auto BuildAdjacency( eastl::span<const u32> indices, u32 vertexCount, u32 *offsets, u32 *triangles ) -> void {
        for ( const auto index: indices ) {
            ++offsets[index + 1];
        }

        for ( u32 vertex{}; vertex < vertexCount; ++vertex ) {
            offsets[vertex + 1] += offsets[vertex];
        }

        eastl::vector<u32> cursor( offsets, offsets + vertexCount );

        for ( usize corner{}; corner < indices.size(); ++corner ) {
            triangles[cursor[indices[corner]]++] = as<u32>( corner / kTriangleCorners );
        }
    }

    auto GeometryWorld::ResolveSimulation( u32 slot, const scene::DeformedMeshComponent &surface ) -> u32 {
        auto &instance{ mInstances[slot] };
        const auto *source{ mArena.GetSource( instance.mMesh ) };
        const auto vertexCount{ source->GetVertexCount() };

        // A pose of another topology ( the mesh changed this frame ) shows the rest mesh until
        // physics publishes again.
        if ( surface.mPositions.size() != vertexCount ) {
            ReleaseSimulation( slot );
            return kGeometryInvalidIndex;
        }

        if ( instance.mSimulation != kGeometryInvalidIndex && mSimulations[instance.mSimulation].mMesh != instance.mMesh ) {
            ReleaseSimulation( slot );
        }

        if ( instance.mSimulation == kGeometryInvalidIndex ) {
            const auto allIndices{ source->GetIndices() };
            const eastl::span<const u32> indices{ allIndices.data(), allIndices.size() - allIndices.size() % kTriangleCorners };
            const u32 positionWords{ vertexCount * kWordsPerFloat4 };
            const u32 adjacencyWords{ vertexCount + 1 + as<u32>( indices.size() ) };
            const u32 words{ ( positionWords + adjacencyWords + kWordsPerFloat4 - 1 ) / kWordsPerFloat4 * kWordsPerFloat4 };

            u32 index{};

            if ( !mFreeSimulations.empty() ) {
                index = mFreeSimulations.back();
                mFreeSimulations.pop_back();
            }
            else {
                index = as<u32>( mSimulations.size() );
                mSimulations.emplace_back();
            }

            const auto offset{ as<u32>( mSimulationData.size() ) };
            mSimulationData.resize( mSimulationData.size() + words, 0u );

            auto *adjacency{ mSimulationData.data() + offset + positionWords };
            BuildAdjacency( indices, vertexCount, adjacency, adjacency + vertexCount + 1 );

            mSimulations[index] = SimulationSlot{
                .mEntity = instance.mEntity,
                .mMesh = instance.mMesh,
                .mVertexCount = vertexCount,
                .mOffset = offset,
                .mWords = words,
            };
            mSimulationLiveWords += words;
            mSimulationUploadAll = true;
            mMembershipDirty = true;
            instance.mSimulation = index;
        }

        auto &simulation{ mSimulations[instance.mSimulation] };

        if ( simulation.mRevision != surface.mRevision ) {
            std::memcpy( mSimulationData.data() + simulation.mOffset, surface.mPositions.data(), surface.mPositions.size() * sizeof( float4 ) );
            simulation.mRevision = surface.mRevision;
            mDirtySimulations.push_back( instance.mSimulation );

            for ( auto &job: mJobs ) {
                if ( job.mSimulation == instance.mSimulation ) {
                    job.mInputRevision = ~job.mDeformedRevision;
                }
            }
        }

        return instance.mSimulation;
    }

    auto GeometryWorld::ReleaseSimulation( u32 slot ) -> void {
        auto &instance{ mInstances[slot] };

        if ( instance.mSimulation == kGeometryInvalidIndex ) {
            return;
        }

        mSimulationLiveWords -= mSimulations[instance.mSimulation].mWords;
        mSimulations[instance.mSimulation] = {};
        mFreeSimulations.push_back( instance.mSimulation );
        instance.mSimulation = kGeometryInvalidIndex;
        mMembershipDirty = true;
    }

    auto GeometryWorld::CompactSimulations() -> void {
        // Released regions leave holes; repack once they outweigh the live data. Cached
        // deformation outputs do not depend on where their inputs live, so no job re-runs.
        if ( mSimulationData.size() <= usize{ mSimulationLiveWords } * kSimulationSlackFactor ) {
            return;
        }

        eastl::vector<u32> packed{};
        packed.reserve( mSimulationLiveWords );

        for ( auto &simulation: mSimulations ) {
            if ( simulation.mOffset == kGeometryInvalidIndex ) {
                continue;
            }

            const auto first{ mSimulationData.begin() + simulation.mOffset };
            simulation.mOffset = as<u32>( packed.size() );
            packed.insert( packed.end(), first, first + simulation.mWords );
        }

        mSimulationData = eastl::move( packed );
        mSimulationUploadAll = true;
    }

    auto GeometryWorld::ScheduleJobs( bool retire ) -> void {
        // Jobs retire only after a full membership walk, which visits every user; partial
        // updates only add. Any change re-lays the cache out and re-runs every job.
        bool relayout{};

        for ( auto &job: mJobs ) {
            if ( !retire ) {
                job.mLastSeen = mPreparationRevision;
            }

            relayout |= job.mLastSeen != mPreparationRevision || job.mOffset == kGeometryInvalidIndex;
        }

        if ( !relayout ) {
            return;
        }

        eastl::vector<u32> remap( mJobs.size(), kGeometryInvalidIndex );
        eastl::vector<DeformationJob> kept{};
        mDeformationFloat4s = 0;
        mJobSlots.clear();

        constexpr u64 capacity{ kGeometryDeformationBudget / sizeof( float4 ) };

        for ( u32 index{}; index < mJobs.size(); ++index ) {
            auto job{ mJobs[index] };

            if ( job.mLastSeen != mPreparationRevision ) {
                continue;
            }

            // Positions then normals. Over budget, skinned meshes fall back to vertex skinning.
            const u64 size{ u64{ job.mVertexCount } * 2 };

            if ( mDeformationFloat4s + size > capacity ) {
                if ( job.mMaterial != kGeometryInvalidIndex ) {
                    MKT_THROW_RUNTIME_ERROR( "Displaced geometry exceeds the deformation cache capacity." );
                }

                if ( !mWarnedDeformationCapacity ) {
                    MKT_CORE_LOGGER_WARN( "Deformation cache capacity reached; remaining meshes use vertex skinning or their rest pose." );
                    mWarnedDeformationCapacity = true;
                }

                continue;
            }

            job.mOffset = mDeformationFloat4s;
            job.mInputRevision = ~job.mDeformedRevision;
            mDeformationFloat4s += as<u32>( size );

            remap[index] = as<u32>( kept.size() );
            mJobSlots.emplace( JobKey{ .mMesh = job.mMesh, .mPalette = job.mPalette, .mMaterial = job.mMaterial, .mSimulation = job.mSimulation }, as<u32>( kept.size() ) );
            kept.push_back( job );
        }

        mJobs = eastl::move( kept );

        // Patch the deformation offsets of every affected record.
        for ( const auto slot: mLiveInstances ) {
            auto &instance{ mInstances[slot] };

            if ( instance.mJob == kGeometryInvalidIndex ) {
                continue;
            }

            instance.mJob = remap[instance.mJob];
            const u32 deformation{ instance.mJob == kGeometryInvalidIndex ? 0u : mJobs[instance.mJob].mOffset + 1 };

            if ( mRecords[slot].mDeformation != deformation ) {
                mRecords[slot].mDeformation = deformation;

                // A job lost to capacity leaves the instance on the vertex-skinning path.
                if ( deformation == 0 ) {
                    mRecords[slot].mFlags &= ~kGeometryStaticBit;
                }

                mDirtyRecords.push_back( slot );
            }
        }

        mDrawTablesDirty = true;
    }

    auto GeometryWorld::IsDeformationPending() const -> bool {
        return eastl::any_of( mJobs.begin(), mJobs.end(), []( const DeformationJob &job ) {
            return job.mDeformedRevision != job.mInputRevision;
        } );
    }

    // ------------------------------------------------------------------------------------
    // Draw tables
    // ------------------------------------------------------------------------------------

    auto GeometryWorld::BuildDrawTables() -> void {
        MKT_PROFILE_NAMED( "GeometryDrawTables" );

        // Live instances in slot order keep every table deterministic.
        mLiveInstances.clear();
        mDynamicInstances.clear();
        mWindInstances.clear();

        for ( u32 slot{}; slot < mInstances.size(); ++slot ) {
            auto &instance{ mInstances[slot] };

            if ( instance.mEntity == entt::null ) {
                continue;
            }

            mLiveInstances.push_back( slot );

            if ( instance.mDynamic ) {
                mDynamicInstances.push_back( slot );
            }

            instance.mWindSlot = kGeometryInvalidIndex;

            if ( ( mRecords[slot].mFlags & kGeometryWindBit ) != 0 ) {
                instance.mWindSlot = as<u32>( mWindInstances.size() );
                mWindInstances.push_back( slot );
            }
        }

        mWindListDirty = true;

        const auto meshCount{ mArena.GetSlotCount() };
        mMeshUsers.assign( meshCount, 0 );

        for ( const auto slot: mLiveInstances ) {
            ++mMeshUsers[mInstances[slot].mMesh];
        }

        const auto classOf{ [&]( u32 slot ) {
            return ( mRecords[slot].mFlags & kGeometryAlphaMask ) >> kGeometryAlphaShift;
        } };

        // DBuffer mesh decals: drawn one by one into the DecalModule's ID target, never by the camera passes.
        const auto inCameraSet{ [&]( u32 slot ) {
            return ( mRecords[slot].mFlags & kGeometryDecalBufferBit ) == 0;
        } };

        mDecalMeshDraws.clear();

        for ( const auto slot: mLiveInstances ) {
            if ( !inCameraSet( slot ) ) {
                const auto &record{ mArena.GetRecord( mInstances[slot].mMesh ) };
                mDecalMeshDraws.push_back( GeometryDecalMeshDraw{ .mSlot = slot, .mIndexCount = record.mIndexCount, .mFirstIndex = record.mFirstIndex } );
            }
        }

        // Camera set: [ opaque per mesh ][ mask per mesh ][ blend per instance ].
        auto &camera{ mCameraDraws };
        camera.mDraws.clear();

        eastl::vector<u32> counts( usize{ meshCount } * 2, 0 );
        eastl::vector<u32> draws( usize{ meshCount } * 2, kGeometryInvalidIndex );

        for ( const auto slot: mLiveInstances ) {
            const auto geometryClass{ classOf( slot ) };

            if ( geometryClass != as<u32>( GeometryClass::eBlend ) ) {
                ++counts[usize{ mInstances[slot].mMesh } * 2 + geometryClass];
            }
        }

        u32 cursor{};

        for ( u32 geometryClass{}; geometryClass < 2; ++geometryClass ) {
            camera.mFirstDraw[geometryClass] = as<u32>( camera.mDraws.size() );

            for ( u32 mesh{}; mesh < meshCount; ++mesh ) {
                const auto count{ counts[usize{ mesh } * 2 + geometryClass] };

                if ( count == 0 ) {
                    continue;
                }

                const auto &record{ mArena.GetRecord( mesh ) };
                draws[usize{ mesh } * 2 + geometryClass] = as<u32>( camera.mDraws.size() );
                camera.mDraws.push_back( GeometryDrawRecord{
                    .mIndexCount = record.mIndexCount,
                    .mFirstIndex = record.mFirstIndex,
                    .mFirstInstance = cursor,
                    .mCapacity = count,
                    .mClass = geometryClass,
                    .mMesh = mesh,
                } );
                cursor += count;
            }
        }

        camera.mFirstDraw[2] = as<u32>( camera.mDraws.size() );

        for ( const auto slot: mLiveInstances ) {
            const auto geometryClass{ classOf( slot ) };
            const auto mesh{ mInstances[slot].mMesh };
            auto drawIndex{ geometryClass < 2 ? draws[usize{ mesh } * 2 + geometryClass] : as<u32>( camera.mDraws.size() ) };

            if ( !inCameraSet( slot ) ) {
                mRecords[slot].mCameraDraw = kGeometryInvalidIndex;
                continue;
            }

            if ( geometryClass == as<u32>( GeometryClass::eBlend ) ) {
                const auto &record{ mArena.GetRecord( mesh ) };
                camera.mDraws.push_back( GeometryDrawRecord{
                    .mIndexCount = record.mIndexCount,
                    .mFirstIndex = record.mFirstIndex,
                    .mFirstInstance = cursor++,
                    .mCapacity = 1,
                    .mClass = geometryClass,
                    .mMesh = mesh,
                } );
            }

            mRecords[slot].mCameraDraw = drawIndex;
        }

        camera.mFirstDraw[3] = as<u32>( camera.mDraws.size() );
        camera.mInstanceCapacity = cursor;

        // Mesh path: each visible opaque or mask instance emits one job per 32 meshlets.
        eastl::array<u32, 2> jobs{};

        for ( const auto slot: mLiveInstances ) {
            const auto geometryClass{ classOf( slot ) };

            if ( geometryClass < 2 ) {
                jobs[geometryClass] += ( mArena.GetRecord( mInstances[slot].mMesh ).mMeshletCount + kGeometryTaskMeshlets - 1 ) / kGeometryTaskMeshlets;
            }
        }

        camera.mJobCapacity = eastl::max( jobs[0], jobs[1] );
        ++camera.mRevision;

        // Light set: [ static per ( mesh, LOD ) ][ cached per instance ][ general per mesh ].
        auto &light{ mLightDraws };
        light.mDraws.clear();
        cursor = 0;

        // Mesh decals cast no shadow: they stay out of every light draw.
        const auto castsShadow{ [&]( u32 slot ) {
            return ( mRecords[slot].mFlags & kGeometryDecalMeshBit ) == 0;
        } };

        const auto pathOf{ [&]( u32 slot ) {
            const auto &record{ mRecords[slot] };

            if ( ( record.mFlags & kGeometryAlphaMask ) != 0 ) {
                return GeometryLightPath::eGeneral;
            }

            if ( ( record.mFlags & kGeometryStaticBit ) != 0 ) {
                return GeometryLightPath::eStatic;
            }

            return record.mDeformation != 0 ? GeometryLightPath::eCached : GeometryLightPath::eGeneral;
        } };

        eastl::vector<u32> staticCounts( meshCount, 0 );
        eastl::vector<u32> generalCounts( meshCount, 0 );
        eastl::vector<u32> staticDraws( meshCount, kGeometryInvalidIndex );
        eastl::vector<u32> generalDraws( meshCount, kGeometryInvalidIndex );

        for ( const auto slot: mLiveInstances ) {
            if ( !castsShadow( slot ) ) {
                continue;
            }

            const auto path{ pathOf( slot ) };
            const auto mesh{ mInstances[slot].mMesh };

            if ( path == GeometryLightPath::eStatic ) {
                ++staticCounts[mesh];
            }
            else if ( path == GeometryLightPath::eGeneral ) {
                ++generalCounts[mesh];
            }
        }

        light.mFirstDraw[0] = 0;

        for ( u32 mesh{}; mesh < meshCount; ++mesh ) {
            const auto count{ staticCounts[mesh] };

            if ( count == 0 ) {
                continue;
            }

            // An instance lands in exactly one LOD, so each LOD draw reserves every instance.
            const auto &record{ mArena.GetRecord( mesh ) };
            const auto &allocation{ mArena.Get( mesh ) };
            const auto *source{ mArena.GetSource( mesh ) };
            const auto lods{ source->GetShadowLods() };
            const i32 vertexOffset{ as<i32>( record.mPositionOffset / kGeometryStaticPositionStride ) };
            staticDraws[mesh] = as<u32>( light.mDraws.size() );

            for ( usize level{}; level < eastl::max<usize>( lods.size(), 1 ); ++level ) {
                light.mDraws.push_back( GeometryDrawRecord{
                    .mIndexCount = lods.empty() ? record.mIndexCount : lods[level].mIndexCount,
                    .mFirstIndex = lods.empty() ? record.mFirstIndex : allocation.mShadowFirstIndex + lods[level].mFirstIndex,
                    .mVertexOffset = vertexOffset,
                    .mFirstInstance = cursor,
                    .mCapacity = count,
                    .mClass = as<u32>( GeometryClass::eOpaque ),
                    .mMesh = mesh,
                } );
                cursor += count;
            }
        }

        light.mFirstDraw[1] = as<u32>( light.mDraws.size() );

        for ( const auto slot: mLiveInstances ) {
            if ( !castsShadow( slot ) || pathOf( slot ) != GeometryLightPath::eCached ) {
                continue;
            }

            const auto mesh{ mInstances[slot].mMesh };
            const auto &record{ mArena.GetRecord( mesh ) };
            mRecords[slot].mLightDraw = as<u32>( light.mDraws.size() );
            light.mDraws.push_back( GeometryDrawRecord{
                .mIndexCount = record.mIndexCount,
                .mFirstIndex = record.mFirstIndex,
                .mVertexOffset = as<i32>( mRecords[slot].mDeformation - 1 ),
                .mFirstInstance = cursor++,
                .mCapacity = 1,
                .mClass = as<u32>( GeometryClass::eOpaque ),
                .mMesh = mesh,
            } );
        }

        light.mFirstDraw[2] = as<u32>( light.mDraws.size() );

        for ( u32 mesh{}; mesh < meshCount; ++mesh ) {
            const auto count{ generalCounts[mesh] };

            if ( count == 0 ) {
                continue;
            }

            const auto &record{ mArena.GetRecord( mesh ) };
            generalDraws[mesh] = as<u32>( light.mDraws.size() );
            light.mDraws.push_back( GeometryDrawRecord{
                .mIndexCount = record.mIndexCount,
                .mFirstIndex = record.mFirstIndex,
                .mFirstInstance = cursor,
                .mCapacity = count,
                .mClass = as<u32>( GeometryClass::eMask ),
                .mMesh = mesh,
            } );
            cursor += count;
        }

        light.mFirstDraw[3] = as<u32>( light.mDraws.size() );
        light.mInstanceCapacity = cursor;
        ++light.mRevision;

        for ( const auto slot: mLiveInstances ) {
            const auto path{ pathOf( slot ) };
            const auto mesh{ mInstances[slot].mMesh };

            if ( !castsShadow( slot ) ) {
                mRecords[slot].mLightDraw = kGeometryInvalidIndex;
            }
            else if ( path == GeometryLightPath::eStatic ) {
                mRecords[slot].mLightDraw = staticDraws[mesh];
            }
            else if ( path == GeometryLightPath::eGeneral ) {
                mRecords[slot].mLightDraw = generalDraws[mesh];
            }

            mRecords[slot].mWind = mInstances[slot].mWindSlot == kGeometryInvalidIndex ? 0u : mInstances[slot].mWindSlot + 1;
        }

        // Draw indices and wind slots live in the records: rewrite them all.
        MarkAll( mDirtyRecords, mRecords );
        mDrawTablesDirty = true;
    }

    // ------------------------------------------------------------------------------------
    // Uploads and deformation
    // ------------------------------------------------------------------------------------

    auto GeometryWorld::RegisterWorldGraph( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<GeometrySceneInfo>() };
        const auto import{ [&]( eastl::string_view name, auto member ) {
            return graph.ImportBuffer( name, [this, member] {
                return this->*member;
            } );
        } };
        const auto importArena{ [&]( eastl::string_view name, auto member ) {
            return graph.ImportBuffer( name, [this, member] {
                return mArena.*member;
            } );
        } };

        // The same names views import: the storages, not the handles, are shared.
        info.mUseMeshShaders = mMeshletsRequired;
        info.mAttributeBuffer = importArena( "GeometryAttributeArena", &GeometryArena::mAttributes );
        info.mIndexBuffer = importArena( "GeometryIndexArena", &GeometryArena::mIndices );
        info.mMeshBuffer = importArena( "GeometryMeshTable", &GeometryArena::mMeshTable );
        info.mShadowLodBuffer = importArena( "GeometryShadowLodTable", &GeometryArena::mShadowLodTable );
        info.mMeshletBuffer = mMeshletsRequired ? importArena( "GeometryMeshletArena", &GeometryArena::mMeshlets ) : FGBufferHandle{};
        info.mInstanceBuffer = import( "GeometryInstances", &GeometryWorld::mInstanceStorage );
        info.mTransformBuffer = import( "GeometryTransforms", &GeometryWorld::mTransformStorage );
        info.mMaterialDeformBuffer = import( "GeometryMaterialDeforms", &GeometryWorld::mMaterialDeformStorage );
        info.mSubsurfaceBuffer = import( "GeometrySubsurfaceKernels", &GeometryWorld::mSubsurfaceStorage );
        info.mPaletteBuffer = import( "GeometryPalettes", &GeometryWorld::mPaletteStorage );
        info.mDeformationBuffer = import( "GeometryDeformationCache", &GeometryWorld::mDeformationStorage );
        info.mSimulationBuffer = import( "GeometrySimulation", &GeometryWorld::mSimulationStorage );
        info.mWindBuffer = import( "GeometryWind", &GeometryWorld::mWindStorage );
        info.mWindListBuffer = import( "GeometryWindInstances", &GeometryWorld::mWindListStorage );
        info.mWindFieldBuffer = import( "GeometryWindField", &GeometryWorld::mWindFieldStorage );
        info.mCameraDrawBuffer = import( "GeometryCameraDraws", &GeometryWorld::mCameraDrawStorage );
        info.mLightDrawBuffer = import( "GeometryLightDraws", &GeometryWorld::mLightDrawStorage );

        info.mSceneBuffer = graph.Create( FGBufferDescription{}
            .SetName( "WorldGeometrySceneRecord" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( sizeof( GeometrySceneRecord ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        // Height maps are sampled as the material shades them.
        info.mMaterialSampler = graph.Create( FGSamplerDescription{}
            .SetName( "WorldGeometry_HeightSampler" )
            .SetMipLevels( 32.0f )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat )
            .SetBorderColor( rhi::kColorWhite ) );

        auto task{ FGTask::Transfer( "WorldGeometryUpload" ) };
        task.CopyDestination( info.mSceneBuffer ).CopyDestination( info.mWindFieldBuffer );

        for ( const auto buffer: { info.mAttributeBuffer, info.mIndexBuffer, info.mMeshBuffer, info.mShadowLodBuffer, info.mInstanceBuffer,
                  info.mTransformBuffer, info.mMaterialDeformBuffer, info.mSubsurfaceBuffer, info.mPaletteBuffer, info.mSimulationBuffer,
                  info.mWindListBuffer, info.mCameraDrawBuffer, info.mLightDrawBuffer } ) {
            task.CopyDestination( buffer );
        }

        if ( info.mMeshletBuffer.mHandle ) {
            task.CopyDestination( info.mMeshletBuffer );
        }

        graph.AddTask( task.Executes( [this]( TransferContext &context, core::Blackboard &blackboard ) {
            const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
            ( void )Upload( context, scene );
            UploadSceneRecord( context, scene );
            UploadWind( context, scene );
        } ) );

        mWindPipeline = CreateComputePipeline( graph, "GeometryWind_Pipeline", "GeometryWind_Comp.slang" );
        mDeformPipeline = CreateComputePipeline( graph, "GeometryDeform_Pipeline", "GeometryDeform_Comp.slang" );

        // Not the two tables it writes: a pass may not both read and write one resource.
        auto deform{ FGTask::Compute( "GeometryDeform" ) };

        for ( const auto buffer: { info.mSceneBuffer, info.mAttributeBuffer, info.mIndexBuffer, info.mMeshBuffer, info.mInstanceBuffer,
                  info.mTransformBuffer, info.mMaterialDeformBuffer, info.mPaletteBuffer, info.mSimulationBuffer, info.mWindListBuffer,
                  info.mWindFieldBuffer } ) {
            deform.Reads( FGPipelineStage::eComputeShader, buffer );
        }

        deform.Writes( info.mWindBuffer ).Writes( info.mDeformationBuffer );

        graph.AddTask( deform.Executes( [this]( ComputeContext &context, core::Blackboard &blackboard ) {
            const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
            SampleWind( context, scene );
            Deform( context, scene );
        } ) );
    }

    auto GeometryWorld::PrepareWorldGraph( FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void {
        Prepare( context, blackboard.Get<GeometrySceneInfo>(), mGraphWorld, GeometryWorldSettings{} );
    }

    auto GeometryWorld::RequireMeshlets() -> bool {
        if ( mMeshletsRequired ) {
            return false;
        }

        mMeshletsRequired = true;
        return true;
    }

    auto GeometryWorld::RequireAccelerationBuildInput() -> void {
        // Storage created before ray tracing was enabled lacks the usage: replace it once.
        for ( auto *storage: { mArena.mAttributes.get(), mArena.mIndices.get() } ) {
            auto &usage{ storage->mDescription.mUsageFlags };

            if ( !usage.Has( rhi::BufferUsageFlagsBits::AccelStructureBuildInput ) ) {
                usage |= rhi::BufferUsageFlagsBits::AccelStructureBuildInput;

                if ( storage->mBuffer ) {
                    mArena.RequestRepack();
                }
            }
        }
    }

    auto GeometryWorld::IsUploadPending() const -> bool {
        return mUploadedRevision != mPreparationRevision;
    }

    auto GeometryWorld::Upload( TransferContext &context, const GeometrySceneInfo &info ) -> bool {
        if ( !IsUploadPending() ) {
            return false;
        }

        MKT_BEGIN_PROFILER_NAMED();

        mArena.Upload( context, info );

        UploadRuns( context, info.mInstanceBuffer, mDirtyRecords, mRecords );
        UploadRuns( context, info.mTransformBuffer, mDirtyTransforms, mTransforms );
        UploadRuns( context, info.mMaterialDeformBuffer, mDirtyMaterialDeforms, mMaterialDeforms );
        UploadRuns( context, info.mSubsurfaceBuffer, mDirtySubsurface, mSubsurfaceKernels );
        UploadPalettes( context, info.mPaletteBuffer );

        // Simulated surfaces: everything after a layout change, otherwise the new poses only.
        if ( mSimulationUploadAll ) {
            if ( !mSimulationData.empty() ) {
                context.Upload( info.mSimulationBuffer, 0, mSimulationData.data(), mSimulationData.size() * sizeof( u32 ) );
            }

            mSimulationUploadAll = false;
            mDirtySimulations.clear();
        }

        eastl::sort( mDirtySimulations.begin(), mDirtySimulations.end() );
        mDirtySimulations.erase( eastl::unique( mDirtySimulations.begin(), mDirtySimulations.end() ), mDirtySimulations.end() );

        for ( const auto index: mDirtySimulations ) {
            const auto &simulation{ mSimulations[index] };

            if ( simulation.mOffset != kGeometryInvalidIndex ) {
                context.Upload( info.mSimulationBuffer, usize{ simulation.mOffset } * sizeof( u32 ), mSimulationData.data() + simulation.mOffset,
                    usize{ simulation.mVertexCount } * sizeof( float4 ) );
            }
        }

        mDirtySimulations.clear();

        if ( mDrawTablesDirty ) {
            for ( const auto [table, buffer]: { eastl::make_pair( &mCameraDraws, info.mCameraDrawBuffer ), eastl::make_pair( &mLightDraws, info.mLightDrawBuffer ) } ) {
                if ( !table->mDraws.empty() ) {
                    context.Upload( buffer, 0, table->mDraws.data(), table->mDraws.size() * sizeof( GeometryDrawRecord ) );
                }
            }

            mDrawTablesDirty = false;
        }

        if ( mWindListDirty && !mWindInstances.empty() ) {
            context.Upload( info.mWindListBuffer, 0, mWindInstances.data(), mWindInstances.size() * sizeof( u32 ) );
        }

        mWindListDirty = false;
        mUploadedRevision = mPreparationRevision;

        return true;
    }

    auto GeometryWorld::UploadWind( TransferContext &context, const GeometrySceneInfo &info ) const -> void {
        // Layout read by base/Wind_Helpers.slang: header, area records, emitter records.
        static const scene::WindField kCalm{};
        const auto &wind{ mGraphWorld ? mGraphWorld->GetWindField() : kCalm };
        const auto &areas{ wind.GetAreas() };
        const auto &emitters{ wind.GetEmitters() };

        context.UploadValue( info.mWindFieldBuffer, 0, wind.GetHeader() );

        if ( !areas.empty() ) {
            context.Upload( info.mWindFieldBuffer, scene::kWindFieldAreasOffset, areas.data(), areas.size() * sizeof( scene::WindAreaData ) );
        }

        if ( !emitters.empty() ) {
            context.Upload( info.mWindFieldBuffer, scene::kWindFieldEmittersOffset, emitters.data(), emitters.size() * sizeof( scene::WindEmitterData ) );
        }
    }

    auto GeometryWorld::UploadSceneRecord( TransferContext &context, const GeometrySceneInfo &info ) const -> void {
        const GeometrySceneRecord record{
            .mInstances = context.GetAddress( info.mInstanceBuffer ),
            .mTransforms = context.GetAddress( info.mTransformBuffer ),
            .mMeshes = context.GetAddress( info.mMeshBuffer ),
            .mAttributes = context.GetAddress( info.mAttributeBuffer ),
            .mIndices = context.GetAddress( info.mIndexBuffer ),
            .mMaterialDeforms = context.GetAddress( info.mMaterialDeformBuffer ),
            .mPalettes = context.GetAddress( info.mPaletteBuffer ),
            .mDeformation = context.GetAddress( info.mDeformationBuffer ),
            .mWind = context.GetAddress( info.mWindBuffer ),
            .mShadowLods = context.GetAddress( info.mShadowLodBuffer ),
            .mInstanceCount = as<u32>( mInstances.size() ),
        };

        context.UploadValue( info.mSceneBuffer, 0, record );
    }

    auto GeometryWorld::SampleWind( ComputeContext &context, const GeometrySceneInfo &info ) const -> void {
        if ( mWindInstances.empty() ) {
            return;
        }

        // Mirrored by GeometryWind_Comp.slang.
        struct Parameters {
            u64 mScene{};
            u64 mField{};
            u64 mInstances{};
            u64 mWind{};
            u32 mCount{};
        };

        const auto count{ as<u32>( mWindInstances.size() ) };

        context.Bind( mWindPipeline );
        context.SetParameters( Parameters{
            .mScene = context.GetAddress( info.mSceneBuffer ),
            .mField = context.GetAddress( info.mWindFieldBuffer ),
            .mInstances = context.GetAddress( info.mWindListBuffer ),
            .mWind = context.GetAddress( info.mWindBuffer ),
            .mCount = count,
        } );
        context.Dispatch( ( count + kGeometryCullGroupSize - 1 ) / kGeometryCullGroupSize, 1, 1 );
    }

    auto GeometryWorld::Deform( ComputeContext &context, const GeometrySceneInfo &info ) -> void {
        if ( !IsDeformationPending() ) {
            return;
        }

        MKT_BEGIN_PROFILER_NAMED();

        // Mirrored by GeometryDeform_Comp.slang.
        struct Parameters {
            u64 mScene{};
            u64 mSimulation{};// region address, 0 = none
            u32 mMesh{};
            u32 mPalette{};  // first palette matrix + 1, 0 = none
            u32 mOffset{};
            u32 mVertexCount{};
            float4 mUvTransform{};
            float2 mHeightMapping{};// scale, midlevel
            i32 mHeightTexture{ kInvalidTextureID };// none = no displacement
            u32 mHeightUvSet{};
            u32 mSampler{};
        };

        constexpr u32 groupSize{ 128 };
        const auto scene{ context.GetAddress( info.mSceneBuffer ) };
        const auto simulations{ context.GetAddress( info.mSimulationBuffer ) };
        const auto sampler{ context.GetSampler( info.mMaterialSampler ) };

        context.Bind( mDeformPipeline );

        for ( auto &job: mJobs ) {
            if ( job.mDeformedRevision == job.mInputRevision || job.mOffset == kGeometryInvalidIndex ) {
                continue;
            }

            u64 simulation{};

            if ( job.mSimulation != kGeometryInvalidIndex ) {
                const auto &source{ mSimulations[job.mSimulation] };

                // A released or reused region belongs to another surface: the job retires with
                // the next membership walk, nothing reads its output until then.
                if ( source.mOffset == kGeometryInvalidIndex || source.mMesh != job.mMesh ) {
                    job.mDeformedRevision = job.mInputRevision;
                    continue;
                }

                simulation = simulations + u64{ source.mOffset } * sizeof( u32 );
            }

            Parameters parameters{
                .mScene = scene,
                .mSimulation = simulation,
                .mMesh = job.mMesh,
                .mPalette = GetPaletteReference( job.mPalette ),
                .mOffset = job.mOffset,
                .mVertexCount = job.mVertexCount,
                .mSampler = sampler,
            };

            if ( const auto *surface{ job.mMaterial == kGeometryInvalidIndex ? nullptr : mMaterials[job.mMaterial].mSurface } ) {
                // Loads the map when nothing else asked for it yet. Its arrival changes the
                // material's revision, which runs this job again.
                const_cast<material::SurfaceMaterial *>( surface )->UpdateTextureResidency();
                const auto &height{ surface->GetHeightMapping() };

                if ( const auto texture{ surface->GetTexture( material::MapType::eHeight ) }; texture && height.mMode == material::HeightMappingMode::eDisplacement ) {
                    parameters.mUvTransform = surface->GetUvTransform();
                    parameters.mHeightMapping = { height.mScale, height.mMidlevel };
                    parameters.mHeightTexture = as<i32>( context.GetExternalSRV( texture ) );
                    parameters.mHeightUvSet = as<u32>( surface->GetUvSet( material::MapType::eHeight ) );
                }
            }

            context.SetParameters( parameters );
            context.Dispatch( ( job.mVertexCount + groupSize - 1 ) / groupSize, 1, 1 );
            job.mDeformedRevision = job.mInputRevision;
        }
    }
}// namespace mikoto::renderer
