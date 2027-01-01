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

#include <bit>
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

#include <Memory/HeapAllocator.hh>

#include <Logging/Logger.hh>

#include <Material/SurfaceMaterial.hh>

#include <Math/Math.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryScene.hh>

#include <Scene/Component.hh>
#include <Scene/Components/DecalComponent.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    using namespace core;

    static constexpr u32 kTriangleCorners{ 3 };
    static constexpr u32 kDeformationRegionCount{ 3 }; // positions, normals, the last frame's positions
    static constexpr u32 kWordsPerFloat4{ 4 };         // u32 words per simulated position
    static constexpr usize kSimulationSlackFactor{ 2 };// repack once released regions outweigh live ones
    static constexpr usize kPaletteSlackFactor{ 2 };   // the same for palette ranges
    static constexpr u64 kFramesToSettle{ 30 };        // before what has moved counts as standing still
    static constexpr u64 kFramesPerSweep{ 120 };       // before what no instance uses any more goes
    static constexpr u32 kDrawGroupKinds{ as<u32>( GeometryWorld::DrawGroupKind::eCount ) };
    static constexpr u32 kJobSlack{ 4 };               // room for this share of meshlet jobs more, once there are too few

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

    static auto GetDrawGroup( u32 mesh, GeometryWorld::DrawGroupKind kind ) -> u32 {
        return mesh * kDrawGroupKinds + as<u32>( kind );
    }

    // Takes an entry out by moving the last one into its place.
    static auto SwapErase( eastl::vector<u32> &values, u32 place ) -> void {
        values[place] = values.back();
        values.pop_back();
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
        mPreviousTransformStorage->mDescription = GetRecordDescription( "GeometryPreviousTransforms" );
        mPartitionStorage->mDescription = GetRecordDescription( "GeometryPartitions" );
        mPartitionSlotStorage->mDescription = GetRecordDescription( "GeometryPartitionSlots" );
        mMaterialDeformStorage->mDescription = GetRecordDescription( "GeometryMaterialDeforms" );
        mPaletteStorage->mDescription = GetRecordDescription( "GeometryPalettes" );
        mDeformationStorage->mDescription = GetRecordDescription( "GeometryDeformationCache" );
        mSimulationStorage->mDescription = GetRecordDescription( "GeometrySimulation" );
        mWindStorage->mDescription = GetRecordDescription( "GeometryWind" );
        mWindListStorage->mDescription = GetRecordDescription( "GeometryWindInstances" );
        mWindFieldStorage->mDescription = GetRecordDescription( "GeometryWindField" );
        mCameraDrawStorage->mDescription = GetRecordDescription( "GeometryCameraDraws" );
        mImpostorStorage->mDescription = GetRecordDescription( "GeometryImpostors" );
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
        mPreviousTransforms.clear();
        mMovedInstances.clear();
        mMovers.clear();
        mEntitySlots.clear();
        mFreeInstances.clear();
        mLiveInstances.clear();
        mDynamicInstances.clear();
        mQueued.clear();
        mQueuedFlags.clear();
        mMaterials.clear();
        mMaterialDeforms.clear();
        mMaterialSlots.clear();
        mScreenMaterialSlots.clear();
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
        mDrawGroups.clear();
        mBlendSlots.clear();
        mMeshUsers.clear();
        mMeshletJobs = {};
        mCoverageCount = 0;
        mPartitions.Clear();
        mImpostors.clear();
        mImpostorPlacements.clear();
        mImpostorNumbers.clear();
        mImpostorPlaces.clear();
        mImpostorsDirty = true;
        mArena.Clear();
        mClusters.Clear();
        mRayClusters.Clear();
        mMeshDetail.Clear();
        mDeformationFloat4s = 0;
        mRebuild = true;
        mHasReleased = false;
        mDrawTablesDirty = true;
        mWindListDirty = true;
        mWindHistoryStale = true;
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
        const memory::AllocationScope memoryOwner{ "Renderer/Meshes" };

        if ( world != mPreparedWorld ) {
            Clear();
            mPreparedWorld = world;
            mChangesCursor = {};
            mPreparedWorldRevision = ~u64{};
        }

        // What moved last time is where it was; what moves now differs from it for a frame.
        bool changed{ !mMovedInstances.empty() };

        for ( const auto slot: mMovedInstances ) {
            mPreviousTransforms[slot] = mTransforms[slot];
            mDirtyPreviousTransforms.push_back( slot );
        }

        mMovedInstances.clear();

        if ( world ) {
            // Several renderers can show one world: the first to prepare after a world
            // change does the work, the rest find nothing new.
            const auto &changes{ world->GetGeometryChanges() };
            bool reset{};
            const auto pending{ changes->GetChangesSince( mChangesCursor, reset ) };
            mRebuild |= reset;

            for ( const auto &change: pending ) {
                Queue( change.mEntity );
            }

            mChangesCursor = changes->GetRevision();
            SettleMovers();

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

        const bool sweeps{ mHasReleased && mCasterChangeFrame >= mNextSweep };

        if ( !changed && !sweeps && !mArena.IsUploadPending() ) {
            return;
        }

        ++mPreparationRevision;

        if ( world && mRebuild ) {
            RebuildMembership( *world );
        }
        else if ( world ) {
            for ( const auto entity: mQueued ) {
                ProcessEntity( *world, entity );
            }
        }

        for ( const auto entity: mQueued ) {
            mQueuedFlags[entt::to_entity( entity )] = entt::null;
        }

        mQueued.clear();
        mRebuild = false;

        if ( sweeps ) {
            SweepUnused();
        }

        // Residency follows membership: a mesh stays resident while any instance draws it.
        mHasStandIns = false;

        for ( u32 mesh{}; mesh < mMeshUsers.size(); ++mesh ) {
            if ( mMeshUsers[mesh] != 0 ) {
                mArena.Touch( mesh, mPreparationRevision );
                mHasStandIns |= mArena.GetSource( mesh )->IsStandIn();
            }
        }

        mArena.CollectUnused( mPreparationRevision );
        mDrawTablesDirty |= mArena.Prepare( context, info );

        CompactSimulations();
        CompactPalettes();
        ScheduleJobs();

        if ( mDrawTablesDirty ) {
            BuildDrawTables();
        }

        mPartitions.Update( [this]( u32 slot ) { return GetBounds( slot ); } );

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

        if ( ensure( info.mPreviousTransformBuffer, mPreviousTransforms.size() * sizeof( mPreviousTransforms[0] ) ) ) {
            MarkAll( mDirtyPreviousTransforms, mPreviousTransforms );
        }

        bool partitionsMoved{ ensure( info.mPartitionBuffer, usize{ mPartitions.GetCount() } * sizeof( GeometryInstancePartition ) ) };
        partitionsMoved |= ensure( info.mPartitionSlotBuffer, usize{ mPartitions.GetCount() } * kGeometryPartitionSize * sizeof( u32 ) );

        if ( partitionsMoved ) {
            mPartitions.UploadAll();
        }

        if ( ensure( info.mMaterialDeformBuffer, mMaterialDeforms.size() * sizeof( GeometryMaterialDeform ) ) ) {
            MarkAll( mDirtyMaterialDeforms, mMaterialDeforms );
        }

        mPaletteUploadAll |= ensure( info.mPaletteBuffer, mPaletteData.size() * sizeof( float4x4 ) );

        if ( ensure( info.mDeformationBuffer, usize{ mDeformationFloat4s } * sizeof( float4 ) ) ) {
            for ( auto &job: mJobs ) {
                job.mDeformedRevision = ~job.mInputRevision;
                job.mHasPrevious = false;
            }
        }

        mSimulationUploadAll |= ensure( info.mSimulationBuffer, mSimulationData.size() * sizeof( u32 ) );

        // This frame's wind at every instance, then the last frame's.
        mWindHistoryStale |= ensure( info.mWindBuffer, mWindInstances.size() * 2 * sizeof( float4 ) );
        mWindListDirty |= ensure( info.mWindListBuffer, mWindInstances.size() * sizeof( u32 ) );
        ensure( info.mWindFieldBuffer, scene::kWindFieldBytes );
        mImpostorsDirty |= ensure( info.mImpostorBuffer, mImpostorPlacements.size() * sizeof( GeometryImpostorPlacement ) );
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

        RetireInstances();
        SweepUnused();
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
            mPreviousTransforms.emplace_back();
        }

        mInstances[slot] = InstanceSlot{ .mEntity = entity };
        mRecords[slot] = {};
        mEntitySlots[index] = slot;

        return slot;
    }

    auto GeometryWorld::ReleaseInstance( u32 slot ) -> void {
        auto &instance{ mInstances[slot] };
        const auto index{ entt::to_entity( instance.mEntity ) };

        if ( index < mEntitySlots.size() && mEntitySlots[index] == slot ) {
            mEntitySlots[index] = kGeometryInvalidIndex;
        }

        Unlist( slot );
        ReleaseSimulation( slot );
        NoteCaster( mRecords[slot] );
        instance = {};
        mRecords[slot] = {};
        mDirtyRecords.push_back( slot );
        mFreeInstances.push_back( slot );
        mHasReleased = true;
    }

    auto GeometryWorld::ProcessEntity( const scene::World &world, entt::entity entity ) -> void {
        const auto &registry{ world.GetRegistry() };

        // It may be gone, or have nothing to draw any more.
        const auto release{ [&] {
            const auto index{ entt::to_entity( entity ) };

            if ( index < mEntitySlots.size() && mEntitySlots[index] != kGeometryInvalidIndex && mInstances[mEntitySlots[index]].mEntity == entity ) {
                ReleaseInstance( mEntitySlots[index] );
                mSharedCache->InvalidateMembership( entity );
            }
        } };

        if ( !registry.valid( entity ) || !registry.all_of<scene::TagComponent, scene::TransformComponent,
                 scene::MaterialComponent, scene::MeshComponent>( entity ) ) {
            release();
            return;
        }

        auto [tag, transform, materialComponent, meshComponent]{
            registry.get<scene::TagComponent, scene::TransformComponent, scene::MaterialComponent, scene::MeshComponent>( entity ) };

        if ( !tag.IsActive() || !meshComponent.HasMesh() || meshComponent.IsReplaced() || !materialComponent.HasMaterial() ) {
            release();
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

        // Mesh residency. A new mesh may take the place of one whose draws the tables still have.
        const auto layout{ mArena.GetLayoutRevision() };
        const auto mesh{ mArena.Acquire( renderData ) };
        mDrawTablesDirty |= mArena.GetLayoutRevision() != layout;
        mArena.Touch( mesh, mPreparationRevision );

        if ( instance.mMesh != mesh ) {
            Unlist( slot );// while its old mesh is known
            instance.mMesh = mesh;
        }

        // Simulated surfaces ( cloth, soft bodies ) draw the shared rest mesh through the
        // deformation cache; only their positions are uploaded.
        u32 simulation{ kGeometryInvalidIndex };
        const auto *morph{ renderData->GetMorphTargets() ? registry.try_get<scene::MorphedMeshComponent>( entity ) : nullptr };

        if ( surface && surface->mRevision != 0 && !renderData->IsSkinned() ) {
            simulation = ResolveSimulation( slot, *surface );
            morph = nullptr;
        }
        else if ( morph && morph->mWeights.size() == renderData->GetMorphTargets()->GetCount() ) {
            simulation = ResolveMorph( slot, *morph );
        }
        else {
            ReleaseSimulation( slot );
            morph = nullptr;
        }

        const bool isMorphed{ morph != nullptr };
        const bool simulated{ simulation != kGeometryInvalidIndex && !isMorphed };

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

        // A skeleton moves its mesh out of the bounds that it was modeled in.
        instance.mHasPosedBounds = false;

        if ( posed ) {
            const auto &range{ mPalettes[palette] };
            const auto bounds{ node->GetSkinnedBounds( { mPaletteData.data() + range.mOffset, range.mCount }, transform.GetWorldTransform() ) };
            instance.mHasPosedBounds = bounds.mIsValid;
            instance.mPosedCenter = ( bounds.mMinimum + bounds.mMaximum ) * 0.5f;
            instance.mPosedExtent = ( bounds.mMaximum - bounds.mMinimum ) * 0.5f;
        }

        // Its morph targets move it as well, by no more than they reach together.
        if ( isMorphed && ( instance.mHasPosedBounds || !posed ) ) {
            const auto size{ glm::length( renderData->GetBoundsExtent() ) };
            instance.mPosedCenter = posed ? instance.mPosedCenter : derived.mCenter;
            instance.mPosedExtent = posed ? instance.mPosedExtent : derived.mExtent;
            instance.mPosedExtent += float3{ size > 0.0f ? morph->mReach * glm::length( instance.mPosedExtent ) / size : 0.0f };
            instance.mHasPosedBounds = true;
        }

        // A screen's picture goes on top of the authored material.
        const auto screen{ scene::FindScreenContent( registry, entity ) };
        const auto authored{ materialComponent.GetMaterialReference() };
        const auto materialSlot{ screen && screen->mPicture ? ResolveScreenMaterial( authored, *screen ) : ResolveMaterial( authored ) };

        mHasReleased |= instance.mMaterial != materialSlot && instance.mMaterial != kGeometryInvalidIndex;
        instance.mMaterial = materialSlot;
        const auto &material{ mMaterials[materialSlot] };

        // Deformation: the cache holds posed (and/or displaced) positions and normals.
        u32 job{ kGeometryInvalidIndex };

        if ( posed || material.mDisplacement || simulated || isMorphed ) {
            job = ResolveJob( mesh, palette, material.mDisplacement ? materialSlot : kGeometryInvalidIndex, simulation );
        }

        // Its own draw starts where the job's vertices do.
        if ( instance.mPalette != palette || instance.mJob != job ) {
            mDrawTablesDirty = true;
            mHasReleased = true;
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
        // camera draws too.
        const bool decalBuffer{ meshComponent.GetDecalMeshMode() == scene::MeshComponent::DecalMeshMode::eBuffer };
        instance.mDecalMesh = meshComponent.IsDecalMesh();
        instance.mDecalBuffer = decalBuffer;
        instance.mShadowOnly = meshComponent.IsShadowOnly();
        const auto *faded{ registry.try_get<scene::FadedComponent>( entity ) };
        instance.mFadeBits = faded ? GetGeometryFadeBits( faded->mAmount ) : 0u;
        instance.mDecalChannels = decalBuffer ? meshComponent.GetDecalMeshChannels() : 0u;

        if ( instance.mDecalMesh ) {
            instance.mDecalLayers = 0;
        }

        // Only these change without a geometry notification.
        instance.mDynamic = surface || posed || screen || isMorphed;

        if ( derived.mRevision != instance.mDerivedRevision ) {
            const auto &m{ derived.mTransform };
            mTransforms[slot] = {
                float4{ m[0][0], m[1][0], m[2][0], m[3][0] },
                float4{ m[0][1], m[1][1], m[2][1], m[3][1] },
                float4{ m[0][2], m[1][2], m[2][2], m[3][2] },
            };
            mDirtyTransforms.push_back( slot );

            // A new instance appears where it is; it didn't come from anywhere.
            if ( instance.mDerivedRevision == 0 ) {
                mPreviousTransforms[slot] = mTransforms[slot];
                mDirtyPreviousTransforms.push_back( slot );
            }
            else {
                mMovedInstances.push_back( slot );
                NoteCaster( mRecords[slot] );
                instance.mMovedAt = mCasterChangeFrame;

                if ( !instance.mIsMoving ) {
                    instance.mIsMoving = true;
                    mMovers.push_back( slot );
                }
            }

            instance.mDerivedRevision = derived.mRevision;
        }

        WriteInstance( slot, derived );
        UpdateListing( slot );
    }

    // What has moved leaves the shadow maps that are kept, and comes back to them once it has stood still.
    auto GeometryWorld::SettleMovers() -> void {
        eastl::erase_if( mMovers, [this]( const u32 slot ) {
            auto &instance{ mInstances[slot] };

            if ( !instance.mIsMoving || instance.mEntity == entt::null ) {
                return true;
            }

            if ( mCasterChangeFrame < instance.mMovedAt + kFramesToSettle ) {
                return false;
            }

            instance.mIsMoving = false;
            Queue( instance.mEntity );
            return true;
        } );
    }

    auto GeometryWorld::HasRestlessCaster( const float3 &center, const f32 radius ) const -> bool {
        const auto isNear{ [&]( const u32 slot ) {
            const auto &record{ mRecords[slot] };
            const auto nearest{ glm::clamp( center, record.mCenter - record.mExtent, record.mCenter + record.mExtent ) };
            return glm::distance( nearest, center ) < radius;
        } };

        return eastl::any_of( mWindInstances.begin(), mWindInstances.end(), isNear ) || eastl::any_of( mDynamicInstances.begin(), mDynamicInstances.end(), isNear );
    }

    auto GeometryWorld::NoteCaster( const GeometryInstanceRecord &record ) -> void {
        if ( ( record.mFlags & kGeometryLiveBit ) != 0 ) {
            const bool isStill{ ( record.mFlags & kGeometryMovingBit ) == 0 && record.mPalette == 0 && record.mDeformation == 0 };
            mCasterChanges.push_back( float4{ record.mCenter, isStill ? 1.0f : 0.0f } );
            mCasterChanges.push_back( float4{ record.mExtent, 0.0f } );
        }
    }

    auto GeometryWorld::WriteInstance( u32 slot, const SceneGeometryCache::Entry &derived ) -> void {
        const auto &instance{ mInstances[slot] };
        const auto &material{ mMaterials[instance.mMaterial] };
        const auto &mesh{ mArena.GetSource( instance.mMesh ) };
        const bool skinnedMesh{ mesh->IsSkinned() };
        const bool wind{ material.mWind && !skinnedMesh };
        const auto &transform{ derived.mTransform };
        f32 scale{ glm::max( glm::length( float3{ transform[0] } ), glm::max( glm::length( float3{ transform[1] } ), glm::length( float3{ transform[2] } ) ) ) };

        // Foliage moves within a fixed envelope: widen the bounds once, cull every pose.
        float3 center{ derived.mCenter };
        float3 extent{ derived.mExtent };

        // Joints may hold the change of units between a mesh and its skeleton, so its scale follows from both sizes.
        if ( instance.mHasPosedBounds ) {
            center = instance.mPosedCenter;
            extent = instance.mPosedExtent;
            const auto size{ glm::length( mesh->GetBoundsExtent() ) };
            scale = size > 0.0f ? glm::length( extent ) / size : scale;
        }

        if ( wind ) {
            const auto &motion{ mMaterialDeforms[instance.mMaterial].mFoliageMotion };
            extent += float3{ ( motion.x * motion.y * 2.0f + motion.z * 2.0f + motion.w * 2.0f ) * scale };
        }

        // The mesh's own bounds do not contain arbitrary animation, displacement or projection.
        const bool affine{ transform[0].w == 0.0f && transform[1].w == 0.0f && transform[2].w == 0.0f && transform[3].w == 1.0f };
        const bool cullable{ affine && ( !skinnedMesh || instance.mHasPosedBounds ) && !material.mDisplacement && extent.x >= 0 && extent.y >= 0 && extent.z >= 0 };
        const bool isRigid{ instance.mJob == kGeometryInvalidIndex && instance.mPalette == kGeometryInvalidIndex };
        const bool isStatic{ isRigid && !wind };

        // Mesh decals blend over the surface beneath them whatever their material's alpha mode.
        // A faded surface leaves out pixels, which only the shaders of masked ones do.
        const bool isFaded{ instance.mFadeBits != 0 };
        const u32 ownClass{ instance.mDecalMesh ? as<u32>( GeometryClass::eBlend ) : material.mClass };
        const u32 geometryClass{ isFaded && ownClass == as<u32>( GeometryClass::eOpaque ) ? as<u32>( GeometryClass::eMask ) : ownClass };

        u32 flags{ kGeometryLiveBit | material.mFaceFlags | instance.mFadeBits | ( geometryClass << kGeometryAlphaShift ) };
        flags |= instance.mDecalMesh ? kGeometryDecalMeshBit : 0u;
        flags |= instance.mDecalBuffer ? kGeometryDecalBufferBit : 0u;
        flags |= instance.mActorStatic ? kGeometryActorStaticBit : 0u;
        flags |= instance.mShadowOnly ? kGeometryShadowOnlyBit : 0u;
        flags |= derived.mMirrored ? kGeometryMirroredBit : 0u;
        flags |= instance.mPickable ? 0u : kGeometryUnpickableBit;
        flags |= cullable ? kGeometryCullableBit : 0u;
        flags |= isStatic ? kGeometryStaticBit : 0u;
        const bool keepsVertices{ isRigid || ( instance.mHasPosedBounds && !material.mDisplacement ) };
        flags |= keepsVertices && geometryClass != as<u32>( GeometryClass::eBlend ) ? kGeometryLodBit : 0u;
        flags |= isRigid && cullable && !isFaded && !material.mKeepsMesh && geometryClass != as<u32>( GeometryClass::eBlend ) && mesh->GetVirtualMesh() ? kGeometryVirtualBit : 0u;
        flags |= wind ? kGeometryWindBit : 0u;
        flags |= instance.mIsMoving ? kGeometryMovingBit : 0u;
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
        record.mCenter = center;
        record.mExtent = extent;
        record.mScale = scale;

        if ( material.mIsAnimeFace ) {
            const auto head{ GetHead( instance.mPalette ) };
            record.mHead = as<u32>( head.mJoint + 1 );
            record.mHeadForward = math::EncodeOctahedral( head.mForward );
            record.mHeadUp = math::EncodeOctahedral( head.mUp );
        }

        if ( std::memcmp( &record, &previous, sizeof( record ) ) != 0 ) {
            mDirtyRecords.push_back( slot );

            // It fades only for the camera: its shadow stays as it is.
            if ( ( ( record.mFlags ^ previous.mFlags ) & kGeometryFadeMask ) == 0 ) {
                NoteCaster( previous );
                NoteCaster( record );
            }

            if ( record.mCenter != previous.mCenter || record.mExtent != previous.mExtent || ( ( record.mFlags ^ previous.mFlags ) & kGeometryCullableBit ) != 0 ) {
                mPartitions.Move( slot );
            }
        }
    }

    auto GeometryWorld::RetireInstances() -> void {
        for ( u32 slot{}; slot < mInstances.size(); ++slot ) {
            if ( mInstances[slot].mEntity != entt::null && mInstances[slot].mLastSeen != mPreparationRevision ) {
                ReleaseInstance( slot );
            }
        }
    }

    auto GeometryWorld::SweepUnused() -> void {
        MKT_PROFILE_NAMED( "GeometrySweep" );

        eastl::vector<bool> materials( mMaterials.size(), false );
        eastl::vector<bool> palettes( mPalettes.size(), false );
        eastl::vector<bool> jobs( mJobs.size(), false );
        const auto mark{ []( eastl::vector<bool> &used, u32 index ) {
            if ( index != kGeometryInvalidIndex ) {
                used[index] = true;
            }
        } };

        for ( const auto &instance: mInstances ) {
            if ( instance.mEntity != entt::null ) {
                mark( materials, instance.mMaterial );
                mark( palettes, instance.mPalette );
                mark( jobs, instance.mJob );
            }
        }

        const auto sweepMaterials{ [&]( auto &slots ) {
            for ( auto it{ slots.begin() }; it != slots.end(); ) {
                if ( materials[it->second] ) {
                    ++it;
                    continue;
                }

                mFreeMaterials.push_back( it->second );
                mMaterials[it->second] = {};
                it = slots.erase( it );
                ++mMaterialRevision;
            }
        } };
        sweepMaterials( mMaterialSlots );
        sweepMaterials( mScreenMaterialSlots );

        for ( auto it{ mPaletteSlots.begin() }; it != mPaletteSlots.end(); ) {
            if ( palettes[it->second] ) {
                ++it;
                continue;
            }

            ReleasePaletteRange( mPalettes[it->second] );
            mPalettes[it->second] = {};
            mFreePalettes.push_back( it->second );
            it = mPaletteSlots.erase( it );
        }

        // ScheduleJobs lays out what is left.
        for ( u32 job{}; job < mJobs.size(); ++job ) {
            mJobs[job].mIsUnused = !jobs[job];
        }

        mHasReleased = false;
        mNextSweep = mCasterChangeFrame + kFramesPerSweep;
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
        return slot;
    }

    auto GeometryWorld::ResolveScreenMaterial( const material::MaterialHandle &source, const scene::ScreenContent &screen ) -> u32 {
        auto [found, inserted]{ mScreenMaterialSlots.try_emplace( ScreenMaterialKey{ source.GetPtr(), screen.mPicture.GetPtr() }, kGeometryInvalidIndex ) };

        if ( inserted ) {
            u32 slot{};

            try {
                slot = AllocateMaterialSlot();
            } catch ( ... ) {
                mScreenMaterialSlots.erase( found );
                throw;
            }

            mMaterials[slot] = MaterialSlot{
                .mSource = source,
                .mSurface = core::checked_cast<const material::SurfaceMaterial *>( source.GetPtr() ),
            };
            found->second = slot;
            RefreshMaterial( slot );
        }

        // Views pack the picture, brightness and fade every frame ( GeometryModule::ResolveMaterials ).
        auto &state{ mMaterials[found->second] };
        state.mScreen = screen;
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

        return found->second;
    }

    auto GeometryWorld::RefreshMaterial( u32 slot ) -> bool {
        auto &state{ mMaterials[slot] };
        const auto &surface{ *state.mSurface };
        const auto previousClass{ state.mClass };
        const auto previousFaces{ state.mFaceFlags };
        const bool previousWind{ state.mWind };
        const bool previousDisplacement{ state.mDisplacement };
        const bool previousKeepsMesh{ state.mKeepsMesh };
        const bool previousFace{ state.mIsAnimeFace };
        const bool previousThroughHair{ state.mShowsThroughHair };

        const auto parameters{ PackMaterialInfo( surface ) };
        const auto model{ surface.GetModel() };
        const bool stylized{ model == material::SurfaceModel::eToon || model == material::SurfaceModel::eCell };

        state.mParameters = parameters;
        state.mRevision = surface.GetRevision();
        state.mClass = GetClass( surface.GetAlphaMode() );
        state.mFaceFlags = surface.IsDoubleSided() ? kGeometryDoubleSidedBit : 0u;
        state.mHasContours = stylized && surface.GetShading().mContourWidth > 0 && surface.GetAlphaMode() == material::AlphaMode::eOpaque;
        state.mFollowsExposure = model == material::SurfaceModel::eUnlit || surface.DoesEmissionFollowExposure() ||
                                 ( model == material::SurfaceModel::eAnime && surface.GetAnime().mOwnLight > 0.0f );
        state.mIsAnime = model == material::SurfaceModel::eAnime;
        state.mIsAnimeFace = state.mIsAnime && surface.GetAnime().mPart == material::AnimePart::eFace;
        state.mShowsThroughHair = state.mIsAnime && surface.GetAnime().mShowsThroughHair;
        state.mAfterDepthOfField = surface.IsTransparent() && surface.IsDrawnAfterDepthOfField();
        state.mHasGraph = !surface.GetGraph()->GetProgram().mInstructions.empty();
        state.mWind = surface.GetFoliageWind().mEnabled;
        state.mDisplacement = surface.GetHeightMapping().mMode == material::HeightMappingMode::eDisplacement &&
                              !surface.GetTexturePath( material::MapType::eHeight ).IsEmpty() && surface.IsTextureUsed( material::MapType::eHeight );

        // Contours and light under the skin. Through a thin leaf it goes in one pass.
        const auto features{ surface.GetFeatures() };
        state.mKeepsMesh = state.mHasContours || ( model == material::SurfaceModel::eOpenPbr && ( features & material::kOpenPbrFeatureSubsurface ) != 0 &&
                                                     ( features & material::kOpenPbrFeatureThinWalled ) == 0 );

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

        // Displacement output depends on the material: re-run its jobs.
        for ( auto &job: mJobs ) {
            if ( job.mMaterial == slot ) {
                job.mInputRevision = ~job.mDeformedRevision;
            }
        }

        ++mMaterialRevision;

        // Classification edits change draw tables and instance flags: rebuild membership.
        return previousClass != state.mClass || previousFaces != state.mFaceFlags || previousWind != state.mWind ||
               previousDisplacement != state.mDisplacement || previousKeepsMesh != state.mKeepsMesh || previousFace != state.mIsAnimeFace || previousThroughHair != state.mShowsThroughHair;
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
            state.mHead.reset();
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

        return state.mValid ? slot : kGeometryInvalidIndex;
    }

    auto GeometryWorld::GetPaletteReference( u32 palette ) const -> u32 {
        if ( palette == kGeometryInvalidIndex || mPalettes[palette].mOffset == kGeometryInvalidIndex ) {
            return 0u;
        }

        return mPalettes[palette].mOffset + 1;
    }

    auto GeometryWorld::GetHead( const u32 palette ) -> animation::HeadBinding {
        if ( palette == kGeometryInvalidIndex ) {
            return {};
        }

        auto &slot{ mPalettes[palette] };

        if ( !slot.mHead ) {
            const auto &skin{ slot.mNode->GetSkinBinding() };
            const auto *skeleton{ slot.mModel ? slot.mModel->GetSkeleton( skin.mRigIndex ) : nullptr };
            slot.mHead = skeleton ? animation::FindHead( skin, *skeleton ) : animation::HeadBinding{};
        }

        return *slot.mHead;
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
        mDrawTablesDirty |= mArena.UseFullMesh( mesh );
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

        mJobs[found->second].mIsUnused = false;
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
        mDrawTablesDirty |= mArena.UseFullMesh( instance.mMesh );
        const auto &source{ mArena.GetSource( instance.mMesh ) };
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
            auto &simulation{ AllocateSimulation( slot, positionWords + adjacencyWords ) };
            simulation.mPoseWords = positionWords;

            auto *adjacency{ mSimulationData.data() + simulation.mOffset + positionWords };
            BuildAdjacency( indices, vertexCount, adjacency, adjacency + vertexCount + 1 );
        }

        auto &simulation{ mSimulations[instance.mSimulation] };

        if ( simulation.mRevision != surface.mRevision ) {
            std::memcpy( mSimulationData.data() + simulation.mOffset, surface.mPositions.data(), surface.mPositions.size() * sizeof( float4 ) );
            simulation.mRevision = surface.mRevision;
            NotePose( instance.mSimulation );
        }

        return instance.mSimulation;
    }

    auto GeometryWorld::AllocateSimulation( const u32 slot, const u32 words ) -> SimulationSlot & {
        auto &instance{ mInstances[slot] };
        const auto aligned{ ( words + kWordsPerFloat4 - 1 ) / kWordsPerFloat4 * kWordsPerFloat4 };

        if ( !mFreeSimulations.empty() ) {
            instance.mSimulation = mFreeSimulations.back();
            mFreeSimulations.pop_back();
        }
        else {
            instance.mSimulation = as<u32>( mSimulations.size() );
            mSimulations.emplace_back();
        }

        auto &simulation{ mSimulations[instance.mSimulation] };
        simulation = SimulationSlot{
            .mEntity = instance.mEntity,
            .mMesh = instance.mMesh,
            .mOffset = as<u32>( mSimulationData.size() ),
            .mWords = aligned,
        };
        mSimulationData.resize( mSimulationData.size() + aligned, 0u );
        mSimulationLiveWords += aligned;
        mSimulationUploadAll = true;
        return simulation;
    }

    auto GeometryWorld::NotePose( const u32 simulation ) -> void {
        mDirtySimulations.push_back( simulation );

        for ( auto &job: mJobs ) {
            if ( job.mSimulation == simulation ) {
                job.mInputRevision = ~job.mDeformedRevision;
            }
        }
    }

    auto GeometryWorld::ResolveMorph( const u32 slot, const scene::MorphedMeshComponent &morph ) -> u32 {
        auto &instance{ mInstances[slot] };

        if ( instance.mSimulation != kGeometryInvalidIndex ) {
            const auto &before{ mSimulations[instance.mSimulation] };

            if ( before.mMesh != instance.mMesh || !before.mIsMorph || before.mPoseWords != morph.mWeights.size() ) {
                ReleaseSimulation( slot );
            }
        }

        if ( instance.mSimulation == kGeometryInvalidIndex ) {
            auto &simulation{ AllocateSimulation( slot, as<u32>( morph.mWeights.size() ) ) };
            simulation.mPoseWords = as<u32>( morph.mWeights.size() );
            simulation.mIsMorph = true;
        }

        auto &simulation{ mSimulations[instance.mSimulation] };

        if ( simulation.mRevision != morph.mRevision ) {
            std::memcpy( mSimulationData.data() + simulation.mOffset, morph.mWeights.data(), morph.mWeights.size() * sizeof( f32 ) );
            simulation.mRevision = morph.mRevision;
            simulation.mIsResting = eastl::all_of( morph.mWeights.begin(), morph.mWeights.end(), []( const f32 weight ) { return weight == 0.0f; } );
            NotePose( instance.mSimulation );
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
        mHasReleased = true;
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

    auto GeometryWorld::ScheduleJobs() -> void {
        // A job that is new or that no instance uses any more lays the cache out anew and runs every job again.
        const bool relayout{ eastl::any_of( mJobs.begin(), mJobs.end(), []( const DeformationJob &job ) {
            return job.mIsUnused || job.mOffset == kGeometryInvalidIndex;
        } ) };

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

            if ( job.mIsUnused ) {
                continue;
            }

            // Positions, normals, last frame's positions. Over budget, skinned meshes fall back to vertex skinning.
            const u64 size{ u64{ job.mVertexCount } * kDeformationRegionCount };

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
            job.mHasPrevious = false;
            mDeformationFloat4s += as<u32>( size );

            remap[index] = as<u32>( kept.size() );
            mJobSlots.emplace( JobKey{ .mMesh = job.mMesh, .mPalette = job.mPalette, .mMaterial = job.mMaterial, .mSimulation = job.mSimulation }, as<u32>( kept.size() ) );
            kept.push_back( job );
        }

        mJobs = eastl::move( kept );

        // Patch the deformation offsets of every affected record.
        for ( u32 slot{}; slot < mInstances.size(); ++slot ) {
            auto &instance{ mInstances[slot] };

            if ( instance.mEntity == entt::null || instance.mJob == kGeometryInvalidIndex ) {
                continue;
            }

            instance.mJob = remap[instance.mJob];
            const u32 deformation{ instance.mJob == kGeometryInvalidIndex ? 0u : mJobs[instance.mJob].mOffset + 1 };

            if ( mRecords[slot].mDeformation != deformation ) {
                mRecords[slot].mDeformation = deformation;

                // A job lost to capacity leaves the instance on the vertex-skinning path.
                if ( deformation == 0 ) {
                    mRecords[slot].mFlags &= ~( kGeometryStaticBit | kGeometryLodBit );
                }

                mDirtyRecords.push_back( slot );
            }
        }

        mDrawTablesDirty = true;
    }

    auto GeometryWorld::IsDeformationPending() const -> bool {
        return eastl::any_of( mJobs.begin(), mJobs.end(), []( const DeformationJob &job ) {
            return job.mDeformedRevision != job.mInputRevision || job.mMoved;
        } );
    }

    // ------------------------------------------------------------------------------------
    // Draw tables
    // ------------------------------------------------------------------------------------

    auto GeometryWorld::FindDrawPlaces( u32 slot ) const -> DrawPlaces {
        const auto &record{ mRecords[slot] };
        const auto mesh{ mInstances[slot].mMesh };
        const bool isDecalBuffer{ ( record.mFlags & kGeometryDecalBufferBit ) != 0 };
        const auto geometryClass{ static_cast<GeometryClass>( ( record.mFlags & kGeometryAlphaMask ) >> kGeometryAlphaShift ) };
        const bool isShadowOnly{ ( record.mFlags & kGeometryShadowOnlyBit ) != 0 };
        const auto &material{ mMaterials[mInstances[slot].mMaterial] };
        DrawPlaces places{
            .mHasOwnDraws = isDecalBuffer,
            .mIsBehindHair = ( material.mIsAnimeFace || material.mShowsThroughHair ) && !isShadowOnly,
        };

        // Shadow-only instances and DBuffer mesh decals are in no camera draw.
        if ( !isDecalBuffer && !isShadowOnly ) {
            if ( geometryClass == GeometryClass::eBlend ) {
                places.mHasOwnDraws = true;
            }
            else {
                places.mCameraGroup = GetDrawGroup( mesh, geometryClass == GeometryClass::eMask ? DrawGroupKind::eCameraMask : DrawGroupKind::eCameraOpaque );
            }
        }

        // Mesh decals cast no shadow.
        if ( ( record.mFlags & kGeometryDecalMeshBit ) == 0 ) {
            if ( geometryClass == GeometryClass::eOpaque && ( record.mFlags & kGeometryStaticBit ) != 0 ) {
                places.mLightGroup = GetDrawGroup( mesh, DrawGroupKind::eLightStatic );
            }
            else if ( geometryClass == GeometryClass::eOpaque && record.mDeformation != 0 ) {
                places.mHasOwnDraws = true;
            }
            else {
                places.mLightGroup = GetDrawGroup( mesh, DrawGroupKind::eLightGeneral );
            }
        }

        return places;
    }

    // Mesh path: an instance emits one job per 32 meshlets. Coarser levels hold fewer of them as a rule, but nothing guarantees it.
    auto GeometryWorld::CountMeshletJobs( u32 mesh ) const -> u32 {
        auto meshlets{ mArena.GetRecord( mesh ).mMeshletCount };

        for ( const auto &lod: mArena.GetSource( mesh )->GetLods() ) {
            meshlets = eastl::max( meshlets, lod.mMeshletCount );
        }

        return ( meshlets + kGeometryTaskMeshlets - 1 ) / kGeometryTaskMeshlets;
    }

    // Whether the tables have draws with room for one more. What is full gets some to spare when they are built again.
    auto GeometryWorld::CanJoin( const DrawPlaces &places ) -> bool {
        const auto hasRoom{ [this]( u32 index ) {
            if ( index == kGeometryInvalidIndex ) {
                return true;
            }

            if ( index >= mDrawGroups.size() ) {
                return false;
            }

            auto &group{ mDrawGroups[index] };

            if ( group.mDraw != kGeometryInvalidIndex && group.mCount < group.mCapacity ) {
                return true;
            }

            group.mGrows |= group.mDraw != kGeometryInvalidIndex;
            return false;
        } };

        const bool isInCamera{ hasRoom( places.mCameraGroup ) };
        const bool isInLight{ hasRoom( places.mLightGroup ) };
        return !places.mHasOwnDraws && !places.mIsBehindHair && isInCamera && isInLight;
    }

    // Everything the lists and counts say about an instance. The draws it has to itself are BuildDrawTables' to make.
    auto GeometryWorld::List( u32 slot ) -> void {
        auto &instance{ mInstances[slot] };
        auto &record{ mRecords[slot] };
        instance.mDraws = FindDrawPlaces( slot );
        instance.mLivePlace = as<u32>( mLiveInstances.size() );
        mLiveInstances.push_back( slot );

        if ( instance.mDynamic ) {
            instance.mDynamicPlace = as<u32>( mDynamicInstances.size() );
            mDynamicInstances.push_back( slot );
        }

        instance.mWindSlot = kGeometryInvalidIndex;

        if ( ( record.mFlags & kGeometryWindBit ) != 0 ) {
            instance.mWindSlot = as<u32>( mWindInstances.size() );
            mWindInstances.push_back( slot );
            mWindListDirty = true;
            mWindHistoryStale = true;
        }

        record.mWind = instance.mWindSlot == kGeometryInvalidIndex ? 0u : instance.mWindSlot + 1;

        if ( instance.mMesh >= mMeshUsers.size() ) {
            mMeshUsers.resize( usize{ instance.mMesh } + 1, 0 );
        }

        ++mMeshUsers[instance.mMesh];
        instance.mIsCoverage = ( record.mFlags & kGeometryAlphaMask ) != 0;
        mCoverageCount += instance.mIsCoverage ? 1u : 0u;

        const auto join{ [this]( u32 index ) {
            return index == kGeometryInvalidIndex ? kGeometryInvalidIndex : ( ++mDrawGroups[index].mCount, mDrawGroups[index].mDraw );
        } };
        record.mCameraDraw = join( instance.mDraws.mCameraGroup );
        record.mLightDraw = join( instance.mDraws.mLightGroup );

        if ( instance.mDraws.mCameraGroup != kGeometryInvalidIndex ) {
            auto &jobs{ mMeshletJobs[instance.mDraws.mCameraGroup % kDrawGroupKinds] };
            instance.mMeshletJobs = CountMeshletJobs( instance.mMesh );
            jobs += instance.mMeshletJobs;

            if ( jobs > mCameraDraws.mJobCapacity ) {
                mCameraDraws.mJobCapacity = jobs + jobs / kJobSlack;
            }
        }

        UpdateImpostor( slot );
        mPartitions.Add( slot );
        mDirtyRecords.push_back( slot );
    }

    auto GeometryWorld::Unlist( u32 slot ) -> void {
        auto &instance{ mInstances[slot] };

        if ( instance.mLivePlace == kGeometryInvalidIndex ) {
            return;
        }

        mPartitions.Remove( slot );

        // The tables are built from nothing then, and so are the counts.
        mDrawTablesDirty |= instance.mDraws.mHasOwnDraws || instance.mDraws.mIsBehindHair;

        mInstances[mLiveInstances.back()].mLivePlace = instance.mLivePlace;
        SwapErase( mLiveInstances, instance.mLivePlace );
        instance.mLivePlace = kGeometryInvalidIndex;

        if ( instance.mDynamicPlace != kGeometryInvalidIndex ) {
            mInstances[mDynamicInstances.back()].mDynamicPlace = instance.mDynamicPlace;
            SwapErase( mDynamicInstances, instance.mDynamicPlace );
            instance.mDynamicPlace = kGeometryInvalidIndex;
        }

        if ( instance.mWindSlot != kGeometryInvalidIndex ) {
            const auto last{ mWindInstances.back() };
            mInstances[last].mWindSlot = instance.mWindSlot;
            mRecords[last].mWind = instance.mWindSlot + 1;
            mDirtyRecords.push_back( last );
            SwapErase( mWindInstances, instance.mWindSlot );
            instance.mWindSlot = kGeometryInvalidIndex;
            mWindListDirty = true;
            mWindHistoryStale = true;
        }

        --mMeshUsers[instance.mMesh];
        mCoverageCount -= instance.mIsCoverage ? 1u : 0u;

        if ( instance.mDraws.mCameraGroup != kGeometryInvalidIndex ) {
            --mDrawGroups[instance.mDraws.mCameraGroup].mCount;
            mMeshletJobs[instance.mDraws.mCameraGroup % kDrawGroupKinds] -= instance.mMeshletJobs;
        }

        if ( instance.mDraws.mLightGroup != kGeometryInvalidIndex ) {
            --mDrawGroups[instance.mDraws.mLightGroup].mCount;
        }
    }

    auto GeometryWorld::UpdateListing( u32 slot ) -> void {
        auto &instance{ mInstances[slot] };

        // New tables take everyone in anyway.
        if ( mDrawTablesDirty ) {
            return;
        }

        const auto places{ FindDrawPlaces( slot ) };
        const bool isSwaying{ ( mRecords[slot].mFlags & kGeometryWindBit ) != 0 };
        const bool isListed{ instance.mLivePlace != kGeometryInvalidIndex };

        if ( isListed && places == instance.mDraws && isSwaying == ( instance.mWindSlot != kGeometryInvalidIndex ) &&
             instance.mDynamic == ( instance.mDynamicPlace != kGeometryInvalidIndex ) ) {
            UpdateImpostor( slot );
            return;
        }

        Unlist( slot );

        if ( mDrawTablesDirty || !CanJoin( places ) ) {
            mDrawTablesDirty = true;
            return;
        }

        List( slot );
    }

    auto GeometryWorld::BuildDrawTables() -> void {
        MKT_PROFILE_NAMED( "GeometryDrawTables" );

        const auto meshCount{ mArena.GetSlotCount() };
        mLiveInstances.clear();
        mDynamicInstances.clear();
        mWindInstances.clear();
        mDecalMeshDraws.clear();
        mBehindHairDraws.clear();
        mBlendSlots.clear();
        mImpostors.clear();
        mImpostorPlacements.clear();
        mImpostorNumbers.clear();
        mImpostorPlaces.clear();
        mImpostorsDirty = true;
        mMeshUsers.assign( meshCount, 0 );
        mMeshletJobs = {};
        mCoverageCount = 0;
        mWindListDirty = true;
        mWindHistoryStale = true;

        // How many instances each group needs room for.
        mDrawGroups.resize( usize{ meshCount } * kDrawGroupKinds );

        for ( auto &group: mDrawGroups ) {
            group.mCount = 0;
        }

        for ( u32 slot{}; slot < mInstances.size(); ++slot ) {
            auto &instance{ mInstances[slot] };
            instance.mLivePlace = kGeometryInvalidIndex;
            instance.mDynamicPlace = kGeometryInvalidIndex;

            if ( instance.mEntity == entt::null ) {
                continue;
            }

            const auto places{ FindDrawPlaces( slot ) };

            for ( const auto group: { places.mCameraGroup, places.mLightGroup } ) {
                if ( group != kGeometryInvalidIndex ) {
                    ++mDrawGroups[group].mCount;
                }
            }
        }

        for ( u32 index{}; index < mDrawGroups.size(); ++index ) {
            auto &group{ mDrawGroups[index] };
            const bool isResident{ mArena.GetSource( index / kDrawGroupKinds ) ? true : false };

            // Another mesh may be in this place by now.
            group.mGrows &= isResident;
            group.mCapacity = !isResident ? 0u : group.mGrows ? std::bit_ceil( eastl::max( group.mCapacity, group.mCount + 1 ) ) : group.mCount;
            group.mDraw = kGeometryInvalidIndex;
            group.mCount = 0;
        }

        // The draws of a group, one for each level of detail. An instance lands in exactly one, so each has room for all.
        u32 cursor{};
        const auto addGroup{ [&]( GeometryDrawTable &table, u32 mesh, DrawGroupKind kind ) {
            auto &group{ mDrawGroups[GetDrawGroup( mesh, kind )] };

            if ( group.mCapacity == 0 ) {
                return;
            }

            const bool isStatic{ kind == DrawGroupKind::eLightStatic };
            const auto &record{ mArena.GetRecord( mesh ) };
            const auto lods{ mArena.GetSource( mesh )->GetLods() };
            const auto firstLodIndex{ mArena.Get( mesh ).mFirstLodIndex };
            group.mDraw = as<u32>( table.mDraws.size() );

            for ( usize level{}; level < eastl::max<usize>( lods.size(), 1 ); ++level ) {
                // Position-only draws take level 0 from the levels' own indices; what reads texture coordinates needs every vertex.
                const bool isFull{ level == 0 && ( !isStatic || lods.empty() ) };
                table.mDraws.push_back( GeometryDrawRecord{
                    .mIndexCount = isFull ? record.mIndexCount : lods[level].mIndexCount,
                    .mFirstIndex = isFull ? record.mFirstIndex : firstLodIndex + lods[level].mFirstIndex,
                    .mVertexOffset = isStatic ? as<i32>( record.mPositionOffset / kGeometryStaticPositionStride ) : 0,
                    .mFirstInstance = cursor,
                    .mCapacity = group.mCapacity,
                    .mClass = as<u32>( kind == DrawGroupKind::eCameraMask || kind == DrawGroupKind::eLightGeneral ? GeometryClass::eMask : GeometryClass::eOpaque ),
                    .mMesh = mesh,
                } );
                cursor += group.mCapacity;
            }
        } };

        // Camera set: [ opaque per ( mesh, level of detail ) ][ mask the same ][ blend per instance ].
        auto &camera{ mCameraDraws };
        camera.mDraws.clear();
        camera.mFirstDraw[0] = 0;

        for ( u32 mesh{}; mesh < meshCount; ++mesh ) {
            addGroup( camera, mesh, DrawGroupKind::eCameraOpaque );
        }

        camera.mFirstDraw[1] = as<u32>( camera.mDraws.size() );

        for ( u32 mesh{}; mesh < meshCount; ++mesh ) {
            addGroup( camera, mesh, DrawGroupKind::eCameraMask );
        }

        camera.mFirstDraw[2] = as<u32>( camera.mDraws.size() );
        camera.mInstanceCapacity = cursor;

        // Light set: [ static per ( mesh, level of detail ) ][ cached per instance ][ general per ( mesh, level of detail ) ].
        auto &light{ mLightDraws };
        light.mDraws.clear();
        light.mFirstDraw[0] = 0;
        cursor = 0;

        for ( u32 mesh{}; mesh < meshCount; ++mesh ) {
            addGroup( light, mesh, DrawGroupKind::eLightStatic );
        }

        light.mFirstDraw[1] = as<u32>( light.mDraws.size() );

        // The instances, and the draws that some have to themselves.
        for ( u32 slot{}; slot < mInstances.size(); ++slot ) {
            auto &record{ mRecords[slot] };

            if ( mInstances[slot].mEntity == entt::null ) {
                continue;
            }

            List( slot );

            const auto &mesh{ mArena.GetRecord( mInstances[slot].mMesh ) };

            if ( mInstances[slot].mDraws.mIsBehindHair ) {
                mBehindHairDraws.push_back( GeometryMeshDraw{ .mSlot = slot, .mIndexCount = mesh.mIndexCount, .mFirstIndex = mesh.mFirstIndex } );
            }

            if ( !mInstances[slot].mDraws.mHasOwnDraws ) {
                continue;
            }

            const auto geometryClass{ ( record.mFlags & kGeometryAlphaMask ) >> kGeometryAlphaShift };

            // DBuffer mesh decals: drawn one by one into the DecalModule's ID target, never by the camera passes.
            if ( ( record.mFlags & kGeometryDecalBufferBit ) != 0 ) {
                mDecalMeshDraws.push_back( GeometryMeshDraw{ .mSlot = slot, .mIndexCount = mesh.mIndexCount, .mFirstIndex = mesh.mFirstIndex } );
                continue;
            }

            if ( geometryClass == as<u32>( GeometryClass::eBlend ) && ( record.mFlags & kGeometryShadowOnlyBit ) == 0 ) {
                record.mCameraDraw = as<u32>( camera.mDraws.size() );
                mBlendSlots.push_back( slot );
                camera.mDraws.push_back( GeometryDrawRecord{
                    .mIndexCount = mesh.mIndexCount,
                    .mFirstIndex = mesh.mFirstIndex,
                    .mFirstInstance = camera.mInstanceCapacity++,
                    .mCapacity = 1,
                    .mClass = geometryClass,
                    .mMesh = mInstances[slot].mMesh,
                } );
            }

            if ( geometryClass == as<u32>( GeometryClass::eOpaque ) && record.mDeformation != 0 ) {
                // Vertices of one place may move apart, so level 0 is the full mesh.
                const auto lods{ mArena.GetSource( mInstances[slot].mMesh )->GetLods() };
                const auto firstLodIndex{ mArena.Get( mInstances[slot].mMesh ).mFirstLodIndex };
                record.mLightDraw = as<u32>( light.mDraws.size() );

                for ( usize level{}; level < eastl::max<usize>( lods.size(), 1 ); ++level ) {
                    light.mDraws.push_back( GeometryDrawRecord{
                        .mIndexCount = level == 0 ? mesh.mIndexCount : lods[level].mIndexCount,
                        .mFirstIndex = level == 0 ? mesh.mFirstIndex : firstLodIndex + lods[level].mFirstIndex,
                        .mVertexOffset = as<i32>( record.mDeformation - 1 ),
                        .mFirstInstance = cursor++,
                        .mCapacity = 1,
                        .mClass = as<u32>( GeometryClass::eOpaque ),
                        .mMesh = mInstances[slot].mMesh,
                    } );
                }
            }
        }

        camera.mFirstDraw[3] = as<u32>( camera.mDraws.size() );
        camera.mJobCapacity = eastl::max( mMeshletJobs[0], mMeshletJobs[1] );
        ++camera.mRevision;
        light.mFirstDraw[2] = as<u32>( light.mDraws.size() );

        for ( u32 mesh{}; mesh < meshCount; ++mesh ) {
            addGroup( light, mesh, DrawGroupKind::eLightGeneral );
        }

        light.mFirstDraw[3] = as<u32>( light.mDraws.size() );
        light.mInstanceCapacity = cursor;
        ++light.mRevision;

        // The last groups were made after their instances.
        for ( const auto slot: mLiveInstances ) {
            if ( const auto group{ mInstances[slot].mDraws.mLightGroup }; group != kGeometryInvalidIndex ) {
                mRecords[slot].mLightDraw = mDrawGroups[group].mDraw;
            }
        }

        // Draw indices, wind slots and placements live in the records: rewrite them all.
        MarkAll( mDirtyRecords, mRecords );
        mDrawTablesDirty = true;
    }

    auto GeometryWorld::GetBounds( u32 slot ) const -> InstancePartitions::Bounds {
        const auto &record{ mRecords[slot] };
        InstancePartitions::Bounds bounds{
            .mCenter = record.mCenter,
            .mExtent = record.mExtent,
            .mIsFinite = ( record.mFlags & kGeometryCullableBit ) != 0,
        };

        // The one that brings its model's card along is seen wherever the model is.
        if ( record.mImpostor != 0 && mImpostorPlacements[record.mImpostor - 1].mIsCarrier != 0 ) {
            const auto &placement{ mImpostorPlacements[record.mImpostor - 1] };
            const auto &rows{ mTransforms[slot] };
            const float4 center{ placement.mCenter, 1.0f };
            const float3 place{ glm::dot( rows[0], center ), glm::dot( rows[1], center ), glm::dot( rows[2], center ) };
            const float3 reach{ placement.mRadius * record.mScale };
            const auto low{ glm::min( bounds.mCenter - bounds.mExtent, place - reach ) };
            const auto high{ glm::max( bounds.mCenter + bounds.mExtent, place + reach ) };
            bounds.mCenter = ( low + high ) * 0.5f;
            bounds.mExtent = ( high - low ) * 0.5f;
        }

        return bounds;
    }

    // Meshes of one node stand alike in their model, wherever the model is.
    auto GeometryWorld::UpdateImpostor( u32 slot ) -> void {
        const auto &derived{ mSharedCache->Resolve( mInstances[slot].mEntity ) };
        const auto *node{ derived.mNode };
        const auto &model{ derived.mModel };
        auto &record{ mRecords[slot] };
        u32 number{};

        if ( model && node && model->GetImpostor() && !derived.mPosed && !derived.mSimulated ) {
            const auto &impostor{ model->GetImpostor() };
            const auto [picture, isUnseen]{ mImpostorNumbers.try_emplace( impostor.GetPtr(), as<u32>( mImpostors.size() ) ) };

            if ( isUnseen ) {
                mImpostors.push_back( impostor );
            }

            // The sphere is the model's; its center moves into the mesh's space, its radius by the node's size.
            const auto &transform{ node->GetTransform() };
            const f32 scale{ glm::max( glm::length( float3{ transform[0] } ), glm::max( glm::length( float3{ transform[1] } ), glm::length( float3{ transform[2] } ) ) ) };
            const auto sphere{ impostor->GetSphere() };
            const float3x3 turn{ glm::normalize( float3{ transform[0] } ), glm::normalize( float3{ transform[1] } ), glm::normalize( float3{ transform[2] } ) };
            const auto rotation{ glm::quat_cast( turn ) };
            const GeometryImpostorPlacement placement{
                .mCenter = float3{ glm::inverse( transform ) * float4{ float3{ sphere }, 1.0f } },
                .mRadius = scale > 0.0f ? sphere.w / scale : 0.0f,
                .mRotation = { rotation.x, rotation.y, rotation.z, rotation.w },
                .mImpostor = picture->second,
                .mIsCarrier = node->GetMeshIndex() == model->GetImpostorCarrier() ? 1u : 0u,
                .mScreenHeight = model->GetImpostorScreenHeight(),
            };

            const auto [place, isNew]{ mImpostorPlaces.try_emplace( node, as<u32>( mImpostorPlacements.size() ) ) };

            if ( isNew ) {
                mImpostorPlacements.push_back( placement );
                mImpostorsDirty = true;
            }
            else if ( std::memcmp( &mImpostorPlacements[place->second], &placement, sizeof( placement ) ) != 0 ) {
                mImpostorPlacements[place->second] = placement;
                mImpostorsDirty = true;
            }

            number = place->second + 1;
        }

        if ( record.mImpostor != number ) {
            record.mImpostor = number;
            mDirtyRecords.push_back( slot );
            mPartitions.Move( slot );
        }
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
        const auto importClusters{ [&]( eastl::string_view name, auto member ) {
            return graph.ImportBuffer( name, [this, member] {
                return mClusters.*member;
            } );
        } };

        // The same names views import: the storages, not the handles, are shared.
        info.mUseMeshShaders = mMeshletsRequired;
        info.mAttributeBuffer = importArena( "GeometryAttributeArena", &GeometryArena::mAttributes );
        info.mIndexBuffer = importArena( "GeometryIndexArena", &GeometryArena::mIndices );
        info.mMeshBuffer = importArena( "GeometryMeshTable", &GeometryArena::mMeshTable );
        info.mLodBuffer = importArena( "GeometryLodTable", &GeometryArena::mLodTable );
        info.mMeshletBuffer = mMeshletsRequired ? importArena( "GeometryMeshletArena", &GeometryArena::mMeshlets ) : FGBufferHandle{};
        info.mInstanceBuffer = import( "GeometryInstances", &GeometryWorld::mInstanceStorage );
        info.mTransformBuffer = import( "GeometryTransforms", &GeometryWorld::mTransformStorage );
        info.mPreviousTransformBuffer = import( "GeometryPreviousTransforms", &GeometryWorld::mPreviousTransformStorage );
        info.mPartitionBuffer = import( "GeometryPartitions", &GeometryWorld::mPartitionStorage );
        info.mPartitionSlotBuffer = import( "GeometryPartitionSlots", &GeometryWorld::mPartitionSlotStorage );
        info.mMaterialDeformBuffer = import( "GeometryMaterialDeforms", &GeometryWorld::mMaterialDeformStorage );
        info.mPaletteBuffer = import( "GeometryPalettes", &GeometryWorld::mPaletteStorage );
        info.mDeformationBuffer = import( "GeometryDeformationCache", &GeometryWorld::mDeformationStorage );
        info.mSimulationBuffer = import( "GeometrySimulation", &GeometryWorld::mSimulationStorage );
        info.mWindBuffer = import( "GeometryWind", &GeometryWorld::mWindStorage );
        info.mWindListBuffer = import( "GeometryWindInstances", &GeometryWorld::mWindListStorage );
        info.mWindFieldBuffer = import( "GeometryWindField", &GeometryWorld::mWindFieldStorage );
        info.mImpostorBuffer = import( "GeometryImpostors", &GeometryWorld::mImpostorStorage );
        info.mVirtualMeshBuffer = importClusters( "VirtualMeshes", &VirtualGeometryWorld::mMeshStorage );
        info.mVirtualNodeBuffer = importClusters( "VirtualNodes", &VirtualGeometryWorld::mNodeStorage );
        info.mVirtualGroupBuffer = importClusters( "VirtualGroups", &VirtualGeometryWorld::mGroupStorage );
        info.mVirtualPageBuffer = importClusters( "VirtualPages", &VirtualGeometryWorld::mPageStorage );
        info.mVirtualPartBuffer = importClusters( "VirtualParts", &VirtualGeometryWorld::mPartStorage );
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

        auto task{ FGTask::Transfer( "WorldGeometryUpload", kPassGroup ) };
        task.CopyDestination( info.mSceneBuffer ).CopyDestination( info.mWindFieldBuffer );

        for ( const auto buffer: { info.mAttributeBuffer, info.mIndexBuffer, info.mMeshBuffer, info.mLodBuffer, info.mInstanceBuffer,
                  info.mTransformBuffer, info.mPreviousTransformBuffer, info.mPartitionBuffer, info.mPartitionSlotBuffer, info.mMaterialDeformBuffer, info.mPaletteBuffer,
                  info.mSimulationBuffer, info.mWindListBuffer, info.mImpostorBuffer, info.mCameraDrawBuffer, info.mLightDrawBuffer, info.mVirtualMeshBuffer, info.mVirtualNodeBuffer,
                  info.mVirtualGroupBuffer, info.mVirtualPageBuffer, info.mVirtualPartBuffer } ) {
            task.CopyDestination( buffer );
        }

        if ( info.mMeshletBuffer.mHandle ) {
            task.CopyDestination( info.mMeshletBuffer );
        }

        graph.AddTask( task.Executes( [this]( TransferContext &context, core::Blackboard &blackboard ) {
            const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
            ( void )Upload( context, scene );
            mClusters.Upload( context, scene );
            UploadSceneRecord( context, scene );
            UploadWind( context, scene );
        } ) );

        mWindPipeline = CreateComputePipeline( graph, "GeometryWind_Pipeline", "GeometryWind_Comp.slang" );
        mDeformPipeline = CreateComputePipeline( graph, "GeometryDeform_Pipeline", "GeometryDeform_Comp.slang" );

        // Not the two tables it writes: a pass may not both read and write one resource.
        auto deform{ FGTask::Compute( "GeometryDeform", kPassGroup ) };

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

        mRayClusters.Register( graph );
    }

    auto GeometryWorld::PrepareWorldGraph( FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void {
        const auto &info{ blackboard.Get<GeometrySceneInfo>() };
        const auto revision{ mClusters.GetRevision() };

        // First, since it writes into the arena's mesh table.
        mClusters.Prepare( context, info, mArena );
        mRayClusters.Prepare( mClusters );
        mDrawTablesDirty |= mMeshDetail.Update( mArena, mRecords );
        mCasterChanges.clear();
        ++mCasterChangeFrame;
        Prepare( context, info, mGraphWorld, GeometryWorldSettings{} );
        mContentRevision += mClusters.GetRevision() != revision ? 1 : 0;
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
        const memory::AllocationScope memoryOwner{ "Renderer/Meshes" };

        if ( !IsUploadPending() ) {
            return false;
        }

        MKT_BEGIN_PROFILER_NAMED();

        mArena.Upload( context, info );

        UploadRuns( context, info.mInstanceBuffer, mDirtyRecords, mRecords );
        UploadRuns( context, info.mTransformBuffer, mDirtyTransforms, mTransforms );
        UploadRuns( context, info.mPreviousTransformBuffer, mDirtyPreviousTransforms, mPreviousTransforms );
        mPartitions.Upload( context, info.mPartitionBuffer, info.mPartitionSlotBuffer );
        UploadRuns( context, info.mMaterialDeformBuffer, mDirtyMaterialDeforms, mMaterialDeforms );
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
                    usize{ simulation.mPoseWords } * sizeof( u32 ) );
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

        if ( mImpostorsDirty && !mImpostorPlacements.empty() ) {
            context.Upload( info.mImpostorBuffer, 0, mImpostorPlacements.data(), mImpostorPlacements.size() * sizeof( GeometryImpostorPlacement ) );
        }

        mImpostorsDirty = false;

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
            .mLods = context.GetAddress( info.mLodBuffer ),
            .mInstanceCount = as<u32>( mInstances.size() ),
            .mVirtualMeshes = context.GetAddress( info.mVirtualMeshBuffer ),
            .mVirtualNodes = context.GetAddress( info.mVirtualNodeBuffer ),
            .mVirtualGroups = context.GetAddress( info.mVirtualGroupBuffer ),
            .mVirtualPages = context.GetAddress( info.mVirtualPageBuffer ),
            .mVirtualParts = context.GetAddress( info.mVirtualPartBuffer ),
        };

        context.UploadValue( info.mSceneBuffer, 0, record );
    }

    auto GeometryWorld::SampleWind( ComputeContext &context, const GeometrySceneInfo &info ) -> void {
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
            u32 mHasPrevious{};
        };

        const auto count{ as<u32>( mWindInstances.size() ) };

        context.Bind( mWindPipeline );
        context.SetParameters( Parameters{
            .mScene = context.GetAddress( info.mSceneBuffer ),
            .mField = context.GetAddress( info.mWindFieldBuffer ),
            .mInstances = context.GetAddress( info.mWindListBuffer ),
            .mWind = context.GetAddress( info.mWindBuffer ),
            .mCount = count,
            .mHasPrevious = mWindHistoryStale ? 0u : 1u,
        } );
        context.Dispatch( ( count + kGeometryCullGroupSize - 1 ) / kGeometryCullGroupSize, 1, 1 );
        mWindHistoryStale = false;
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
            u32 mHasPrevious{};
            u64 mMorphWeights{};// 0 = none
        };

        constexpr u32 groupSize{ 128 };
        const auto scene{ context.GetAddress( info.mSceneBuffer ) };
        const auto simulations{ context.GetAddress( info.mSimulationBuffer ) };
        const auto sampler{ context.GetSampler( info.mMaterialSampler ) };

        context.Bind( mDeformPipeline );

        for ( auto &job: mJobs ) {
            const bool changed{ job.mDeformedRevision != job.mInputRevision };

            // A pose that came to rest runs once more, so its last positions are where it is.
            if ( ( !changed && !job.mMoved ) || job.mOffset == kGeometryInvalidIndex ) {
                continue;
            }

            u64 simulation{};
            u64 morphWeights{};

            if ( job.mSimulation != kGeometryInvalidIndex ) {
                const auto &source{ mSimulations[job.mSimulation] };

                // A released or reused region belongs to another surface: the job retires with
                // the next membership walk, nothing reads its output until then.
                if ( source.mOffset == kGeometryInvalidIndex || source.mMesh != job.mMesh ) {
                    job.mDeformedRevision = job.mInputRevision;
                    job.mMoved = false;
                    continue;
                }

                const auto region{ simulations + u64{ source.mOffset } * sizeof( u32 ) };
                simulation = source.mIsMorph ? 0 : region;
                morphWeights = source.mIsMorph && !source.mIsResting ? region : 0;
            }

            Parameters parameters{
                .mScene = scene,
                .mSimulation = simulation,
                .mMesh = job.mMesh,
                .mPalette = GetPaletteReference( job.mPalette ),
                .mOffset = job.mOffset,
                .mVertexCount = job.mVertexCount,
                .mSampler = sampler,
                .mHasPrevious = job.mHasPrevious ? 1u : 0u,
                .mMorphWeights = morphWeights,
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
            job.mMoved = changed && job.mHasPrevious;
            job.mHasPrevious = true;
        }
    }
}// namespace mikoto::renderer
