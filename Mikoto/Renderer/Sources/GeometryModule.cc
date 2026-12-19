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

// Per-view geometry: scene binding, material descriptors, uploads, deformation and wind,
// camera culling ( frustum, two-phase Hi-Z occlusion ) and the light-view batches.
//
// Pass order of a view:
//
//   GeometryUpload       transfer   world uploads ( once per world change ), view material
//                                   table, scene record, cull view, blend order
//   GeometryDeform       compute    wind per foliage instance; pending deformation jobs
//   GeometryReset        compute    command templates for each stream
//   GeometryCull[Seed]   compute    instances -> instanced draws ( or meshlet jobs )
//   GeometryFinalize     compute    compaction, blend order, task dispatch arguments
//   ( seed depth )
//   GeometryHiZ*         compute    depth pyramid
//   GeometryCullFinal    compute    final + recovery streams, visibility history

#include <cstring>
#include <limits>

#include <EASTL/algorithm.h>
#include <EASTL/bit.h>
#include <EASTL/sort.h>

#include <Core/CVar.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>

#include <Scene/Component.hh>

namespace mikoto::renderer {
    using namespace core;

    // Mirrors of the compute shaders' push constants.
    struct CullPushConstants {
        u64 mScene{};
        u64 mViews{};
        u64 mDraws{};
        u64 mCommands{};
        u64 mInstances{};
        u64 mRecovery{};
        u64 mRecoveryInstances{};
        u64 mHistory{};
        u64 mJobs{};
        u64 mJobCounts{};
        u64 mRecoveryJobs{};
        u64 mRecoveryJobCounts{};
        u64 mStatistics{};
        u32 mSlotCount{};
        u32 mMode{};
        u32 mCommandStride{};
        u32 mJobCapacity{};
    };

    struct ResetPushConstants {
        u64 mDraws{};
        u64 mCommands{};
        u64 mCounts{};
        u64 mStatistics{};
        u32 mDrawCount{};
        u32 mCommandStride{};
        u32 mInstanceStride{};
        u32 mCountStride{};
    };

    struct FinalizePushConstants {
        u64 mDraws{};
        u64 mCommands{};
        u64 mCounts{};
        u64 mBlendOrder{};
        u64 mJobCounts{};
        u64 mJobs{};
        u64 mCullView{};
        uint4 mSegments{};
        u32 mDrawCount{};
        u32 mCommandStride{};
        u32 mFlags{};
        u32 mJobCapacity{};
        u32 mJobFlags{};
        uint3 mPadding{};
    };

    struct WindPushConstants {
        u64 mScene{};
        u64 mField{};
        u64 mInstances{};
        u64 mWind{};
        u32 mCount{};
    };

    static constexpr u32 kCullModeCamera{ 0 };
    static constexpr u32 kCullModeSeed{ 1 };
    static constexpr u32 kCullModeFinal{ 2 };
    static constexpr u32 kCullModeLight{ 3 };
    static constexpr u32 kCullModeView{ 4 };
    static constexpr u32 kFinalizeCompactBit{ 1u << 0 };
    static constexpr u32 kFinalizeBlendOrderBit{ 1u << 1 };
    static constexpr u32 kCountsPerView{ 4 };
    static constexpr u32 kHiZBuildGroupSize{ 8 };

    static auto GetGroupCount( u32 count, u32 groupSize ) -> u32 {
        return ( count + groupSize - 1 ) / groupSize;
    }

    static auto GetRecordUsage() -> rhi::BufferUsageFlags {
        return rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest;
    }

    static auto CreateBuffer( FrameGraph &graph, eastl::string_view name, usize bytes, rhi::BufferUsageFlags extra = rhi::BufferUsageFlagsBits::None ) -> FGBufferHandle {
        return graph.Create( FGBufferDescription{}
            .SetName( name )
            .SetUsage( GetRecordUsage() | extra )
            .SetSizeBytes( bytes )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
    }

    static auto CreatePipeline( FrameGraph &graph, eastl::string_view name, eastl::string_view shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    // Inward planes of a view-projection: left, right, bottom, top, near ( z >= 0 ), far.
    static auto GetFrustumPlanes( const float4x4 &viewProjection ) -> eastl::array<float4, 6> {
        const auto rows{ glm::transpose( viewProjection ) };

        return { rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[2], rows[3] - rows[2] };
    }

    // ------------------------------------------------------------------------------------
    // Consumer helpers
    // ------------------------------------------------------------------------------------

    auto UseGeometryScene( FGTask &task, const GeometrySceneInfo &scene, FGPipelineStage stage ) -> void {
        for ( const auto buffer: { scene.mSceneBuffer, scene.mAttributeBuffer, scene.mMeshBuffer, scene.mInstanceBuffer, scene.mTransformBuffer,
                  scene.mMaterialBuffer, scene.mMaterialDeformBuffer, scene.mPaletteBuffer, scene.mDeformationBuffer, scene.mWindBuffer } ) {
            task.Reads( stage, buffer );
        }

        if ( scene.mMeshletBuffer.mHandle ) {
            task.Reads( stage, scene.mMeshletBuffer );
        }
    }

    auto UseGeometryStream( FGTask &task, const GeometrySceneInfo &scene, const GeometryViewInfo &view, GeometryStream stream, FGPipelineStage stage ) -> void {
        const auto &list{ view.mStreams[as<usize>( stream )] };

        task.IndexBuffer( scene.mIndexBuffer )
            .IndirectArguments( list.mCommands )
            .Reads( stage, list.mInstances );

        if ( view.mIndirectCount ) {
            task.IndirectArguments( list.mCounts );
        }

        if ( scene.mUseMeshShaders ) {
            // The job regions open with the task dispatch arguments.
            task.IndirectArguments( list.mJobs )
                .Reads( FGPipelineStage::eTaskShader, list.mJobs )
                .Reads( FGPipelineStage::eTaskShader, view.mCullView );

            // The seed draws build the Hi-Z, so only the later streams test meshlets against it.
            if ( stream != GeometryStream::eSeed ) {
                for ( u32 level{}; level < view.mHiZLevelCount; ++level ) {
                    task.Reads( FGPipelineStage::eTaskShader, view.mHiZLevels[level] );
                }
            }
        }
    }

    auto GetGeometryAddresses( RasterContext &context, const GeometrySceneInfo &scene, const GeometryViewInfo &view, GeometryStream stream ) -> GeometryDrawAddresses {
        const auto &list{ view.mStreams[as<usize>( stream )] };

        return GeometryDrawAddresses{
            .mScene = context.GetAddress( scene.mSceneBuffer ),
            .mInstances = context.GetAddress( list.mInstances ),
            .mJobs = list.mJobs.mHandle ? context.GetAddress( list.mJobs ) : 0,
            .mJobCapacity = view.mJobCapacity,
        };
    }

    auto GeometryDrawAddresses::GetInstances( GeometryClass geometryClass, bool meshPath ) const -> core::u64 {
        // Mesh path: the class's job region; its header holds the task arguments and cull inputs.
        return meshPath ? mJobs + as<usize>( geometryClass ) * GetGeometryJobRegionBytes( mJobCapacity ) : mInstances;
    }

    auto IsGeometryMeshPath( const GeometrySceneInfo &scene, GeometryClass geometryClass ) -> bool {
        return scene.mUseMeshShaders && geometryClass != GeometryClass::eBlend;
    }

    auto DrawGeometryStream( RasterContext &context, const GeometrySceneInfo &scene, const GeometryViewInfo &view,
        GeometryStream stream, GeometryClass geometryClass ) -> void {
        if ( !scene.mMeshesVisible || !scene.mCameraDraws ) {
            return;
        }

        const auto &table{ *scene.mCameraDraws };
        const auto segment{ as<usize>( geometryClass ) };
        const auto first{ table.mFirstDraw[segment] };
        const auto count{ table.mFirstDraw[segment + 1] - first };
        const auto drawCount{ as<u32>( table.mDraws.size() ) };
        const auto &list{ view.mStreams[as<usize>( stream )] };

        if ( count == 0 ) {
            return;
        }

        auto state{ DrawIndexedIndirectState{}
            .SetIndexBuffer( scene.mIndexBuffer )
            .SetBuffer( list.mCommands )
            .SetFirstDraw( drawCount + first )
            .SetDrawCount( count ) };

        if ( view.mIndirectCount ) {
            state.SetCountBuffer( list.mCounts ).SetCountOffset( as<u32>( segment * sizeof( u32 ) ) );
        }

        context.DrawIndexedIndirect( state );
    }

    auto CreateGeometryPipelines( FrameGraph &graph, const GeometrySceneInfo &scene, const char *name,
        const FGPipelineDescription &base, const char *vertexShader, const char *meshShader ) -> GeometryPipelines {
        GeometryPipelines pipelines{};

        auto vertex{ base };
        vertex.SetName( string::Format( "{}_Vertex", name ) )
            .PushShader( vertexShader, FGStageType::eVertex );
        pipelines.mVertex = graph.Create( vertex );

        if ( scene.mUseMeshShaders ) {
            auto mesh{ base };
            mesh.SetName( string::Format( "{}_Mesh", name ) )
                .PushShader( "GeometryTask_Amp.slang", FGStageType::eTask )
                .PushShader( meshShader, FGStageType::eMesh );
            pipelines.mMesh = graph.Create( mesh );
        }

        return pipelines;
    }

    auto UseGeometryDraws( FGTask &task, const GeometrySceneInfo &scene, const GeometryViewInfo &view, GeometryStream stream ) -> void {
        UseGeometryScene( task, scene, FGPipelineStage::eVertexShader );

        if ( scene.mUseMeshShaders ) {
            UseGeometryScene( task, scene, FGPipelineStage::eTaskShader );
            UseGeometryScene( task, scene, FGPipelineStage::eMeshShader );
        }

        UseGeometryStream( task, scene, view, stream, FGPipelineStage::eVertexShader );
    }

    auto HasGeometryClass( const GeometrySceneInfo &scene, GeometryClass geometryClass ) -> bool {
        if ( !scene.mMeshesVisible || !scene.mCameraDraws ) {
            return false;
        }

        const auto segment{ as<usize>( geometryClass ) };
        return scene.mCameraDraws->mFirstDraw[segment + 1] > scene.mCameraDraws->mFirstDraw[segment];
    }

    auto DispatchGeometryStream( RasterContext &context, const GeometryViewInfo &view, GeometryStream stream, GeometryClass geometryClass ) -> void {
        const auto &list{ view.mStreams[as<usize>( stream )] };

        context.DispatchMeshIndirect( list.mJobs, as<u32>( as<usize>( geometryClass ) * GetGeometryJobRegionBytes( view.mJobCapacity ) ) );
    }

    // ------------------------------------------------------------------------------------
    // GeometryViewBatch
    // ------------------------------------------------------------------------------------

    auto GeometryViewBatch::Register( FrameGraph &graph, eastl::string_view name, u32 maxViews, GeometryDrawSet set, FGBufferHandle after ) -> void {
        mName = name;
        mSet = set;
        mMaxViews = eastl::min( maxViews, kGeometryMaxLightViews );
        mViews.clear();

        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        mIndirectCount = device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::DrawIndirectCount ) &&
                         device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::DrawIndirectCount );

        mViewBuffer = CreateBuffer( graph, mName + "_Views", mMaxViews * sizeof( GeometryCullView ) );
        mCommands = CreateBuffer( graph, mName + "_Commands", 65'536, rhi::BufferUsageFlagsBits::IndirectDraw );
        mInstances = CreateBuffer( graph, mName + "_Instances", 65'536 );
        mCounts = CreateBuffer( graph, mName + "_Counts", mMaxViews * kCountsPerView * sizeof( u32 ), rhi::BufferUsageFlagsBits::IndirectDraw );

        const auto resetPipeline{ CreatePipeline( graph, mName + "_ResetPipeline", "GeometryCullReset_Comp.slang" ) };
        const auto cullPipeline{ CreatePipeline( graph, mName + "_CullPipeline", "GeometryCull_Comp.slang" ) };
        const auto finalizePipeline{ CreatePipeline( graph, mName + "_FinalizePipeline", "GeometryCullFinalize_Comp.slang" ) };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        auto upload{ FGTask::Transfer( mName + "_Upload" ) };
        upload.CopyDestination( mViewBuffer )
            .CopyDestination( mCommands )
            .CopyDestination( mInstances );

        // The views come from CPU state that pass prepares.
        if ( after.mHandle ) {
            upload.CopySource( after );
        }

        graph.AddTask( upload
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<GeometrySceneInfo>() };
                const auto &table{ mSet == GeometryDrawSet::eLight ? *info.mLightDraws : *info.mCameraDraws };

                if ( mSource ) {
                    mViews.clear();
                    mSource( mViews );

                    if ( mViews.size() > mMaxViews ) {
                        mViews.resize( mMaxViews );
                    }
                }

                mDrawCount = as<u32>( table.mDraws.size() );
                mInstanceCapacity = table.mInstanceCapacity;
                mFirstDraw = table.mFirstDraw;

                const auto views{ as<u32>( eastl::max<usize>( mViews.size(), 1 ) ) };
                context.EnsureBufferCapacity( mCommands, eastl::max<usize>( usize{ views } * mDrawCount * 2 * sizeof( DrawIndexedIndirectCommand ), 64 ) );
                context.EnsureBufferCapacity( mInstances, eastl::max<usize>( usize{ views } * mInstanceCapacity * sizeof( u32 ), 64 ) );

                if ( !mViews.empty() ) {
                    context.Upload( mViewBuffer, 0, mViews.data(), mViews.size() * sizeof( GeometryCullView ) );
                }
            } ) );

        const auto drawBuffer{ set == GeometryDrawSet::eLight ? scene.mLightDrawBuffer : scene.mCameraDrawBuffer };

        graph.AddTask( FGTask::Compute( mName + "_Reset" )
            .Reads( drawBuffer )
            .Writes( mCommands )
            .Writes( mCounts )
            .Executes( [this, resetPipeline]( ComputeContext &context, Blackboard &blackboard ) {
                if ( mViews.empty() || mDrawCount == 0 ) {
                    return;
                }

                const auto &info{ blackboard.Get<GeometrySceneInfo>() };
                context.Bind( resetPipeline );
                context.SetParameters( ResetPushConstants{
                    .mDraws = context.GetAddress( GetDrawBuffer( info ) ),
                    .mCommands = context.GetAddress( mCommands ),
                    .mCounts = context.GetAddress( mCounts ),
                    .mDrawCount = mDrawCount,
                    .mCommandStride = mDrawCount * 2,
                    .mInstanceStride = mInstanceCapacity,
                    .mCountStride = kCountsPerView,
                } );
                context.Dispatch( GetGroupCount( mDrawCount, kGeometryCullGroupSize ), as<u32>( mViews.size() ), 1 );
            } ) );

        {
            auto task{ FGTask::Compute( mName + "_Cull" ) };
            UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );
            task.Reads( drawBuffer )
                .Reads( scene.mShadowLodBuffer )
                .Reads( mViewBuffer )
                .ReadsWrites( mCommands )
                .Writes( mInstances );

            graph.AddTask( task.Executes( [this, cullPipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<GeometrySceneInfo>() };
                const auto slots{ as<u32>( info.mInstanceSlotCount ) };

                if ( mViews.empty() || mDrawCount == 0 || slots == 0 || !info.mMeshesVisible ) {
                    return;
                }

                context.Bind( cullPipeline );
                context.SetParameters( CullPushConstants{
                    .mScene = context.GetAddress( info.mSceneBuffer ),
                    .mViews = context.GetAddress( mViewBuffer ),
                    .mDraws = context.GetAddress( GetDrawBuffer( info ) ),
                    .mCommands = context.GetAddress( mCommands ),
                    .mInstances = context.GetAddress( mInstances ),
                    .mSlotCount = slots,
                    .mMode = mSet == GeometryDrawSet::eLight ? kCullModeLight : kCullModeView,
                    .mCommandStride = mDrawCount * 2,
                } );
                context.Dispatch( GetGroupCount( slots, kGeometryCullGroupSize ), as<u32>( mViews.size() ), 1 );
            } ) );
        }

        graph.AddTask( FGTask::Compute( mName + "_Finalize" )
            .Reads( drawBuffer )
            .ReadsWrites( mCommands )
            .ReadsWrites( mCounts )
            .Executes( [this, finalizePipeline]( ComputeContext &context, Blackboard &blackboard ) {
                if ( mViews.empty() || mDrawCount == 0 ) {
                    return;
                }

                const auto &info{ blackboard.Get<GeometrySceneInfo>() };
                context.Bind( finalizePipeline );
                context.SetParameters( FinalizePushConstants{
                    .mDraws = context.GetAddress( GetDrawBuffer( info ) ),
                    .mCommands = context.GetAddress( mCommands ),
                    .mCounts = context.GetAddress( mCounts ),
                    .mSegments = uint4{ mFirstDraw[0], mFirstDraw[1], mFirstDraw[2], mFirstDraw[3] },
                    .mDrawCount = mDrawCount,
                    .mCommandStride = mDrawCount * 2,
                    .mFlags = mIndirectCount ? kFinalizeCompactBit : 0u,
                } );
                context.Dispatch( GetGroupCount( mDrawCount, kGeometryCullGroupSize ), as<u32>( mViews.size() ), 1 );
            } ) );
    }

    auto GeometryViewBatch::SetViews( eastl::span<const GeometryCullView> views ) -> void {
        mViews.assign( views.begin(), views.begin() + eastl::min<usize>( views.size(), mMaxViews ) );
    }

    auto GeometryViewBatch::SetViewSource( ViewSource source ) -> void {
        mSource = eastl::move( source );
    }

    auto MakeGeometryCullView( const float4x4 &viewProjection, u32 flags, const float4 *clipPlane ) -> GeometryCullView {
        GeometryCullView view{};
        const auto planes{ GetFrustumPlanes( viewProjection ) };
        eastl::copy( planes.begin(), planes.end(), view.mPlanes.begin() );
        view.mViewProjection = viewProjection;
        view.mFlags = flags | kGeometryCullFrustumBit;

        if ( clipPlane ) {
            view.mPlanes[6] = *clipPlane;
            view.mFlags |= kGeometryCullClipPlaneBit;
        }

        return view;
    }

    auto GeometryViewBatch::Use( FGTask &task, FGPipelineStage stage ) const -> void {
        task.IndirectArguments( mCommands )
            .Reads( stage, mInstances );

        if ( mIndirectCount ) {
            task.IndirectArguments( mCounts );
        }
    }

    auto GeometryViewBatch::GetInstanceList( RasterContext &context, u32 ) const -> u64 {
        // Every view's firstInstance already includes its base in the shared list.
        return context.GetAddress( mInstances );
    }

    auto GeometryViewBatch::GetDrawBuffer( const GeometrySceneInfo &scene ) const -> FGBufferHandle {
        return mSet == GeometryDrawSet::eLight ? scene.mLightDrawBuffer : scene.mCameraDrawBuffer;
    }

    auto GeometryViewBatch::Draw( RasterContext &context, const GeometrySceneInfo &scene, u32 view, GeometryLightPath path ) const -> void {
        DrawSegment( context, scene, view, as<usize>( path ) );
    }

    auto GeometryViewBatch::Draw( RasterContext &context, const GeometrySceneInfo &scene, u32 view, GeometryClass geometryClass ) const -> void {
        DrawSegment( context, scene, view, as<usize>( geometryClass ) );
    }

    auto GeometryViewBatch::DrawSegment( RasterContext &context, const GeometrySceneInfo &scene, u32 view, usize segment ) const -> void {
        const auto first{ mFirstDraw[segment] };
        const auto count{ mFirstDraw[segment + 1] - first };

        if ( view >= mViews.size() || count == 0 || !scene.mMeshesVisible ) {
            return;
        }

        auto state{ DrawIndexedIndirectState{}
            .SetIndexBuffer( scene.mIndexBuffer )
            .SetBuffer( mCommands )
            .SetFirstDraw( view * mDrawCount * 2 + mDrawCount + first )
            .SetDrawCount( count ) };

        if ( mIndirectCount ) {
            state.SetCountBuffer( mCounts ).SetCountOffset( as<u32>( ( view * kCountsPerView + segment ) * sizeof( u32 ) ) );
        }

        context.DrawIndexedIndirect( state );
    }

    auto GeometryViewBatch::GetViewCount() const -> u32 {
        return as<u32>( mViews.size() );
    }

    auto GeometryViewBatch::GetCommands() const -> FGBufferHandle {
        return mCommands;
    }

    // ------------------------------------------------------------------------------------
    // GeometryModule: settings
    // ------------------------------------------------------------------------------------

    GeometryModule::GeometryModule() = default;
    GeometryModule::~GeometryModule() = default;

    auto GeometryModule::SetScene( const scene::World *scene ) -> void {
        auto state{ scene ? scene->GetRenderState() : mWorldState && !mScene ? mWorldState : core::Ref<WorldRenderState>::New() };

        if ( mWorldState != state ) {
            mWorldState = eastl::move( state );
            mWorld = &mWorldState->GetGeometry();
            mMaterials.clear();
            mDirtyMaterials.clear();
            mResidencyRevision = ~u64{};
            mOcclusionHistoryValid = false;
        }

        mScene = scene;
    }

    auto GeometryModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto GeometryModule::SetCullingDebugCamera( const scene::Camera *camera ) -> void {
        mCullingDebugCamera = camera;
    }

    auto GeometryModule::SetFrustumCullingEnabled( bool enabled ) -> void {
        mFrustumCullingEnabled = enabled;
    }

    auto GeometryModule::SetStaticActorsOnly( bool enabled ) -> void {
        mStaticActorsOnly = enabled;
    }

    auto GeometryModule::SetOcclusionCullingEnabled( bool enabled ) -> void {
        mOcclusionHistoryValid &= mOcclusionCullingEnabled == enabled;
        mOcclusionCullingEnabled = enabled;
    }

    auto GeometryModule::SetMeshesVisible( bool visible ) -> void {
        mMeshesVisible = visible;
    }

    auto GeometryModule::SetFoliageWindEnabled( bool enabled ) -> void {
        mFoliageWindEnabled = enabled;
    }

    auto GeometryModule::SetMeshShadersAllowed( bool allowed ) -> void {
        mMeshShadersAllowed = allowed;
    }

    auto GeometryModule::SetAccelerationBuildInputEnabled( bool enabled ) -> void {
        mAccelerationBuildInput = enabled;
    }

    auto GeometryModule::IsOcclusionCullingEnabled() const -> bool {
        return mOcclusionCullingEnabled;
    }

    auto GeometryModule::HasStylizedContours() const -> bool {
        return mHasStylizedContours;
    }

    auto GeometryModule::GetSharedMaterialCount() const -> usize {
        return mWorld ? mWorld->mMaterialSlots.size() : 0;
    }

    auto GeometryModule::GetContentRevision() const -> u64 {
        return mWorld ? mWorld->mContentRevision + mMaterialContentRevision : 0;
    }

    auto GeometryModule::FindMeshAllocation( const MeshRenderData *mesh ) const -> const GeometryMeshAllocation * {
        return mWorld ? mWorld->mArena.Find( mesh ) : nullptr;
    }

    auto GeometryModule::GetGeometryLayoutRevision() const -> u64 {
        return mWorld ? mWorld->mArena.GetLayoutRevision() : 0;
    }

    auto GeometryModule::FindInstanceSlot( entt::entity entity ) const -> u32 {
        if ( !mWorld ) {
            return kGeometryInvalidIndex;
        }

        const auto index{ entt::to_entity( entity ) };

        if ( index >= mWorld->mEntitySlots.size() ) {
            return kGeometryInvalidIndex;
        }

        // A recycled entity index may still point at the previous owner's slot.
        const auto slot{ mWorld->mEntitySlots[index] };
        return slot != kGeometryInvalidIndex && mWorld->mInstances[slot].mEntity == entity ? slot : kGeometryInvalidIndex;
    }

    auto GeometryModule::GetInstanceTransform( u32 slot ) const -> float4x4 {
        float4x4 transform{ 1.0f };

        if ( !mWorld || slot >= mWorld->mTransforms.size() ) {
            return transform;
        }

        // Stored as three rows of an affine 3x4; GLM indexes [column][row].
        const auto &rows{ mWorld->mTransforms[slot] };

        for ( u32 row{}; row < 3; ++row ) {
            for ( u32 column{}; column < 4; ++column ) {
                transform[column][row] = rows[row][column];
            }
        }

        return transform;
    }

    auto GeometryModule::GetDeformationRevision( u32 slot ) const -> u64 {
        if ( !mWorld || slot >= mWorld->mInstances.size() ) {
            return 0;
        }

        // The input revision moves with the pose or displacement inputs; the cache is rewritten
        // in the same frame, before any pass that reads it.
        const auto job{ mWorld->mInstances[slot].mJob };
        return job < mWorld->mJobs.size() ? mWorld->mJobs[job].mInputRevision : 0;
    }

    auto GeometryModule::GetStatistics() const -> GeometryStatistics {
        if ( !mWorld ) {
            return {};
        }

        return GeometryStatistics{
            .mInstances = as<u32>( mWorld->mLiveInstances.size() ),
            .mMeshes = mWorld->mArena.GetSlotCount(),
            .mMaterials = as<u32>( mWorld->mMaterialSlots.size() ),
            .mCameraDraws = as<u32>( mWorld->mCameraDraws.mDraws.size() ),
            .mLightDraws = as<u32>( mWorld->mLightDraws.mDraws.size() ),
            .mDeformationJobs = as<u32>( mWorld->mJobs.size() ),
            .mWindInstances = as<u32>( mWorld->mWindInstances.size() ),
        };
    }

    auto GeometryModule::AppendHighlightedDraws( eastl::vector<DrawIndexedIndirectCommand> &commands, eastl::vector<u32> &instances ) const -> void {
        if ( !mWorld || !mMeshesVisible ) {
            return;
        }

        for ( const auto slot: mWorld->mLiveInstances ) {
            const auto &record{ mWorld->mRecords[slot] };

            if ( ( record.mFlags & kGeometryHighlightedBit ) == 0 ) {
                continue;
            }

            const auto &mesh{ mWorld->mArena.GetRecord( record.mMesh ) };
            commands.push_back( DrawIndexedIndirectCommand{
                .mIndexCount = mesh.mIndexCount,
                .mInstanceCount = 1,
                .mFirstIndex = mesh.mFirstIndex,
                .mFirstInstance = as<u32>( instances.size() ),
            } );
            instances.push_back( slot );
        }
    }

    // ------------------------------------------------------------------------------------
    // GeometryModule: scene registration
    // ------------------------------------------------------------------------------------

    auto GeometryModule::RegisterScene( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mSheenModule.RegisterPasses( graph );
        mSheenAlbedo = graph.GetData<SheenModuleInfo>().mAlbedo;

        auto &info{ graph.GetOrCreate<GeometrySceneInfo>() };
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        const auto *registry{ CVarRegistry::GetPtr() };
        const auto feature{ [&]( rhi::GpuFeatureSupportFlags flag ) {
            return device->IsFeatureRequested( flag ) && device->IsFeatureSupported( flag );
        } };

        // The mesh path needs task shaders to cull meshlets; without them the vertex path is faster.
        mUseMeshShaders = mMeshShadersAllowed && feature( rhi::GpuFeatureSupportFlagsBits::MeshShaders ) &&
                          feature( rhi::GpuFeatureSupportFlagsBits::TaskShaders ) &&
                          ( !registry || registry->GetValue<bool>( "mesh_shader_geometry", true ) );
        mIndirectCount = feature( rhi::GpuFeatureSupportFlagsBits::DrawIndirectCount );
        info.mUseMeshShaders = mUseMeshShaders;

        RegisterSceneImports( graph );
        RegisterSceneUpload( graph );
        RegisterDeformation( graph );
    }

    auto GeometryModule::RegisterSceneImports( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<GeometrySceneInfo>() };
        const auto import{ [&]( eastl::string_view name, auto member ) {
            return graph.ImportBuffer( name, [this, member] {
                return mWorld->*member;
            } );
        } };
        const auto importArena{ [&]( eastl::string_view name, auto member ) {
            return graph.ImportBuffer( name, [this, member] {
                return mWorld->mArena.*member;
            } );
        } };

        // World storage: shared by every view of the world, created on first import.
        info.mAttributeBuffer = importArena( "GeometryAttributeArena", &GeometryArena::mAttributes );
        info.mIndexBuffer = importArena( "GeometryIndexArena", &GeometryArena::mIndices );
        info.mMeshBuffer = importArena( "GeometryMeshTable", &GeometryArena::mMeshTable );
        info.mShadowLodBuffer = importArena( "GeometryShadowLodTable", &GeometryArena::mShadowLodTable );
        info.mMeshletBuffer = mUseMeshShaders ? importArena( "GeometryMeshletArena", &GeometryArena::mMeshlets ) : FGBufferHandle{};
        info.mInstanceBuffer = import( "GeometryInstances", &GeometryWorld::mInstanceStorage );
        info.mTransformBuffer = import( "GeometryTransforms", &GeometryWorld::mTransformStorage );
        info.mMaterialDeformBuffer = import( "GeometryMaterialDeforms", &GeometryWorld::mMaterialDeformStorage );
        info.mSubsurfaceBuffer = import( "GeometrySubsurfaceKernels", &GeometryWorld::mSubsurfaceStorage );
        info.mPaletteBuffer = import( "GeometryPalettes", &GeometryWorld::mPaletteStorage );
        info.mDeformationBuffer = import( "GeometryDeformationCache", &GeometryWorld::mDeformationStorage );
        info.mSimulationBuffer = import( "GeometrySimulation", &GeometryWorld::mSimulationStorage );
        info.mWindBuffer = import( "GeometryWind", &GeometryWorld::mWindStorage );
        info.mWindListBuffer = import( "GeometryWindInstances", &GeometryWorld::mWindListStorage );
        info.mCameraDrawBuffer = import( "GeometryCameraDraws", &GeometryWorld::mCameraDrawStorage );
        info.mLightDrawBuffer = import( "GeometryLightDraws", &GeometryWorld::mLightDrawStorage );

        // View storage: this graph's descriptors and addresses.
        info.mMaterialBuffer = CreateBuffer( graph, "GeometryMaterials", 65'536 );
        info.mSceneBuffer = CreateBuffer( graph, "GeometrySceneRecord", sizeof( GeometrySceneRecord ) );

        info.mBasicSampler = graph.Create( FGSamplerDescription{}
            .SetName( "BasicSampler_Sampler01" )
            .SetFilter( rhi::SamplerFilter::eNearest )
            .SetWrap( rhi::SamplerWrapMode::eRepeat )
            .SetBorderColor( rhi::kColorWhite ) );

        // Every coverage test samples alpha with the shading filter, so depth and colour agree.
        info.mMaterialSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Geometry_MaterialSampler" )
            .SetMipLevels( 32.0f )
            .SetMaxAnisotropy( 8.0f )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat )
            .SetBorderColor( rhi::kColorWhite ) );
    }

    auto GeometryModule::RegisterSceneUpload( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<GeometrySceneInfo>() };
        // The world graph uploads the world tables; a view uploads its materials and scene record.
        auto task{ FGTask::Transfer( "GeometryUpload" ) };
        task.CopyDestination( info.mMaterialBuffer ).CopyDestination( info.mSceneBuffer );

        graph.AddTask( task.Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
            PrepareView( context, blackboard );
        } ) );
    }

    auto GeometryModule::RegisterDeformation( FrameGraph &graph ) -> void {
        mWindPipeline = CreatePipeline( graph, "GeometryWind_Pipeline", "GeometryWind_Comp.slang" );
        mDeformPipeline = CreatePipeline( graph, "GeometryDeform_Pipeline", "GeometryDeform_Comp.slang" );

        const auto &info{ graph.GetData<GeometrySceneInfo>() };
        const auto *weather{ graph.TryGetData<WeatherModuleInfo>() };
        const auto field{ weather ? weather->mWindField : FGBufferHandle{} };

        // Every scene table except the two this pass writes: a pass may not both read and
        // write one resource ( UseGeometryScene would declare reads of the wind and cache ).
        auto task{ FGTask::Compute( "GeometryDeform" ) };

        for ( const auto buffer: { info.mSceneBuffer, info.mAttributeBuffer, info.mIndexBuffer, info.mMeshBuffer, info.mInstanceBuffer,
                  info.mTransformBuffer, info.mMaterialBuffer, info.mMaterialDeformBuffer, info.mPaletteBuffer, info.mSimulationBuffer,
                  info.mWindListBuffer } ) {
            task.Reads( FGPipelineStage::eComputeShader, buffer );
        }

        task.Writes( info.mWindBuffer )
            .Writes( info.mDeformationBuffer );

        if ( field.mHandle ) {
            task.Reads( field );
        }

        graph.AddTask( task.Executes( [this, field]( ComputeContext &context, Blackboard &blackboard ) {
            const auto &info{ blackboard.Get<GeometrySceneInfo>() };

            // Wind is a view setting: a frozen view keeps its slots at rest instead.
            if ( !mWorld->mWindInstances.empty() ) {
                const auto count{ as<u32>( mWorld->mWindInstances.size() ) };

                context.Bind( mWindPipeline );
                context.SetParameters( WindPushConstants{
                    .mScene = context.GetAddress( info.mSceneBuffer ),
                    .mField = field.mHandle && mFoliageWindEnabled ? context.GetAddress( field ) : 0,
                    .mInstances = context.GetAddress( info.mWindListBuffer ),
                    .mWind = context.GetAddress( info.mWindBuffer ),
                    .mCount = count,
                } );
                context.Dispatch( GetGroupCount( count, kGeometryCullGroupSize ), 1, 1 );
            }

            mWorld->Deform( context, info, mDeformPipeline );
        } ) );
    }

    // ------------------------------------------------------------------------------------
    // GeometryModule: per-frame view preparation
    // ------------------------------------------------------------------------------------

    auto GeometryModule::PrepareWorldGraph( core::u64 frame ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &graph{ mWorldState->GetRenderGraph() };
        auto *world{ mWorld };

        if ( mUseMeshShaders && world->RequireMeshlets() ) {
            graph.RequestRebuild();
        }

        // Ray tracing builds bottom levels straight from the arenas.
        if ( mAccelerationBuildInput ) {
            world->RequireAccelerationBuildInput();
        }

        graph.AddWork( "Geometry",
            [world]( FrameGraph &worldGraph ) {
                world->RegisterWorldGraph( worldGraph );
            },
            [world]( FGResourcePreparationContext &context, Blackboard &blackboard ) {
                world->PrepareWorldGraph( context, blackboard );
            } );

        graph.Prepare( frame );
    }

    auto GeometryModule::ExecuteWorldGraph( core::u64 frame ) -> void {
        mWorldState->GetRenderGraph().Execute( frame );
    }

    auto GeometryModule::PrepareWorld( FGResourcePreparationContext &context, Blackboard &blackboard ) -> void {
        auto &info{ blackboard.Get<GeometrySceneInfo>() };

        // The world graph prepared the world earlier this frame ( PrepareWorldGraph ).
        info.mCameraDraws = &mWorld->mCameraDraws;
        info.mLightDraws = &mWorld->mLightDraws;
        info.mDecalMeshDraws = &mWorld->mDecalMeshDraws;
        info.mInstanceSlotCount = as<u32>( mWorld->mInstances.size() );
        info.mMeshesVisible = mMeshesVisible && mScene;
    }

    auto GeometryModule::PushTexture( TransferContext &context, const rhi::TextureHandle &texture ) -> i32 {
        if ( !texture ) {
            return kInvalidTextureID;
        }

        // One import per texture per frame, however many materials share it.
        const auto [found, inserted]{ mFrameTextures.try_emplace( texture.GetPtr(), kInvalidTextureID ) };

        if ( inserted ) {
            found->second = as<i32>( context.GetExternalSRV( texture ) );
        }

        return found->second;
    }

    auto GeometryModule::ResolveMaterials( TransferContext &context, const GeometrySceneInfo &info ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        const auto &world{ *mWorld };
        const auto count{ world.mMaterials.size() };
        const bool residency{ mResidencyRevision != world.mPreparationRevision };

        // Self-capture: a capture's canonical material samples its own output, so this view
        // shows the authored material on that object instead.
        mCaptureMaterials.clear();

        if ( mScene ) {
            const auto &registry{ mScene->GetRegistry() };

            for ( const auto [entity, capture, authored]: registry.view<scene::TextureRenderComponent, scene::MaterialComponent>().each() ) {
                const auto canonical{ capture.GetMaterial() };

                if ( !canonical || capture.GetViewMaterial() ) {
                    continue;
                }

                if ( const auto found{ world.mMaterialSlots.find( canonical.GetPtr() ) }; found != world.mMaterialSlots.end() ) {
                    mCaptureMaterials[found->second] = authored.GetMaterialReference();
                }
            }
        }

        // Graph programs: appended every frame because they import their own textures.
        mGraphPayload.Begin();
        mGraphBindings.assign( count, material::MaterialGraphBinding{} );

        for ( u32 slot{}; slot < count; ++slot ) {
            const auto &state{ world.mMaterials[slot] };

            if ( state.mSource && state.mHasGraph ) {
                mGraphBindings[slot] = mGraphPayload.Append( context, state.mSurface->GetGraph()->GetProgram() );
                mGraphBindings[slot].mConstantMask &= mGraphBindings[slot].mConnectedMask;
            }
        }

        const auto parameterBytes{ count * sizeof( MeshMaterialInfo ) };
        const auto previousAddress{ context.GetAddress( info.mMaterialBuffer ) };
        const auto programAddress{ mGraphPayload.Prepare( context, info.mMaterialBuffer, eastl::max<usize>( parameterBytes, sizeof( MeshMaterialInfo ) ) ) };
        const bool replaced{ previousAddress != context.GetAddress( info.mMaterialBuffer ) };

        if ( mMaterials.size() != count || replaced ) {
            mMaterials.resize( count );

            for ( u32 slot{}; slot < count; ++slot ) {
                mDirtyMaterials.push_back( slot );
            }

            // Force the comparison below to rewrite every row.
            for ( auto &row: mMaterials ) {
                row.mAlbedoIndex = std::numeric_limits<i32>::min();
            }
        }

        mFrameTextures.clear();
        mHasStylizedContours = false;

        const auto sheen{ as<u32>( context.GetSRV( mSheenAlbedo ) ) };

        for ( u32 slot{}; slot < count; ++slot ) {
            const auto &state{ world.mMaterials[slot] };

            if ( !state.mSource ) {
                continue;
            }

            const auto capture{ mCaptureMaterials.find( slot ) };
            auto *surface{ const_cast<material::SurfaceMaterial *>( capture != mCaptureMaterials.end()
                    ? core::checked_cast<const material::SurfaceMaterial *>( capture->second.GetPtr() )
                    : state.mSurface ) };

            if ( residency ) {
                surface->UpdateTextureResidency();
            }

            auto material{ capture != mCaptureMaterials.end() ? PackMaterialInfo( *surface ) : state.mParameters };
            material.mGraph = mGraphBindings[slot];

            if ( material.mGraph.mProgram ) {
                material.mGraph.mProgram += programAddress - 1;
            }

            PackMaterialTextures( *surface, material, [&]( material::MapType type ) {
                return PushTexture( context, surface->GetTexture( type ) );
            } );

            // A screen's video goes on top of its surface material: the composed frame, brightness and fade.
            if ( const auto &player{ state.mVideoPlayer }; player && capture == mCaptureMaterials.end() ) {
                const auto frame{ player->HasPicture() ? player->GetTexture() : rhi::TextureHandle{} };

                ApplyVideoMaterial( material, VideoMaterialPacking{
                    .mMaterial = state.mVideoMaterial,
                    .mTexture = PushTexture( context, frame ),
                    .mSize = frame ? uint2{ frame->GetWidth(), frame->GetHeight() } : uint2{},
                    .mFade = state.mVideoFade,
                } );
            }

            material.mSheenOptions.w = sheen;
            FinishMaterialInfo( material );
            mHasStylizedContours |= state.mHasContours;

            if ( std::memcmp( &material, &mMaterials[slot], sizeof( material ) ) != 0 ) {
                mMaterials[slot] = material;
                mDirtyMaterials.push_back( slot );
            }
        }

        eastl::sort( mDirtyMaterials.begin(), mDirtyMaterials.end() );
        mDirtyMaterials.erase( eastl::unique( mDirtyMaterials.begin(), mDirtyMaterials.end() ), mDirtyMaterials.end() );

        for ( usize first{}; first < mDirtyMaterials.size(); ) {
            usize run{ 1 };

            while ( first + run < mDirtyMaterials.size() && mDirtyMaterials[first + run] == mDirtyMaterials[first] + run ) {
                ++run;
            }

            context.Upload( info.mMaterialBuffer, usize{ mDirtyMaterials[first] } * sizeof( MeshMaterialInfo ), mMaterials.data() + mDirtyMaterials[first], run * sizeof( MeshMaterialInfo ) );
            first += run;
        }

        if ( !mDirtyMaterials.empty() ) {
            ++mMaterialContentRevision;
        }

        mDirtyMaterials.clear();
        mGraphPayload.Upload( context, info.mMaterialBuffer, eastl::max<usize>( parameterBytes, sizeof( MeshMaterialInfo ) ) );

        mResidencyRevision = world.mPreparationRevision;
    }

    auto GeometryModule::SortBlendDraws() -> void {
        const auto &table{ mWorld->mCameraDraws };
        const auto first{ table.mFirstDraw[2] };
        const auto count{ table.mFirstDraw[3] - first };

        mBlendOrder.resize( count );
        mBlendKeys.resize( count );

        if ( count == 0 || !mCamera ) {
            for ( u32 rank{}; rank < count; ++rank ) {
                mBlendOrder[rank] = first + rank;
            }

            return;
        }

        // Back to front by view depth of the instance centre; the object ID breaks ties stably.
        const auto &view{ mCamera->GetViewMatrix() };

        for ( u32 rank{}; rank < count; ++rank ) {
            mBlendOrder[rank] = first + rank;
        }

        // Blend draws hold one instance each: find their slots through the records.
        for ( const auto slot: mWorld->mLiveInstances ) {
            const auto &record{ mWorld->mRecords[slot] };

            if ( record.mCameraDraw < first || record.mCameraDraw >= first + count ) {
                continue;
            }

            const auto center{ view * float4{ record.mCenter, 1.0f } };
            const f32 depth{ center.z != 0.0f ? -center.z : 0.0f };
            const auto bits{ eastl::bit_cast<u32>( depth ) };
            const auto ascending{ bits ^ ( ( bits & 0x80000000u ) ? 0xFFFFFFFFu : 0x80000000u ) };
            mBlendKeys[record.mCameraDraw - first] = ( u64{ ascending ^ 0xFFFFFFFFu } << 32 ) | record.mObjectID;
        }

        eastl::sort( mBlendOrder.begin(), mBlendOrder.end(), [&]( u32 left, u32 right ) {
            const auto a{ mBlendKeys[left - first] };
            const auto b{ mBlendKeys[right - first] };
            return a != b ? a < b : left < right;
        } );
    }

    auto GeometryModule::BuildCullView( bool occlusion ) const -> GeometryCullView {
        // A debug camera culls the scene as seen from elsewhere, without occlusion.
        const auto *camera{ mCullingDebugCamera ? mCullingDebugCamera : mCamera };
        GeometryCullView view{};

        if ( camera ) {
            const auto planes{ GetFrustumPlanes( camera->GetViewProjection() ) };
            eastl::copy( planes.begin(), planes.end(), view.mPlanes.begin() );
            view.mViewProjection = camera->GetViewProjection();
        }

        view.mFlags = camera && mFrustumCullingEnabled ? kGeometryCullFrustumBit : 0u;
        view.mFlags |= mStaticActorsOnly ? kGeometryCullStaticActorsBit : 0u;

        if ( occlusion && !mCullingDebugCamera ) {
            view.mFlags |= kGeometryCullOcclusionBit;
            view.mFlags |= mOcclusionHistoryValid ? kGeometryCullHistoryBit : 0u;
        }

        return view;
    }

    auto GeometryModule::PrepareView( TransferContext &context, Blackboard &blackboard ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &info{ blackboard.Get<GeometrySceneInfo>() };
        const auto &world{ *mWorld };
        ResolveMaterials( context, info );

        // The scene record: every table address this view's shaders read.
        const auto address{ [&]( FGBufferHandle handle ) {
            return handle.mHandle ? context.GetAddress( handle ) : u64{};
        } };

        const GeometrySceneRecord record{
            .mInstances = address( info.mInstanceBuffer ),
            .mTransforms = address( info.mTransformBuffer ),
            .mMeshes = address( info.mMeshBuffer ),
            .mAttributes = address( info.mAttributeBuffer ),
            .mIndices = address( info.mIndexBuffer ),
            .mMeshlets = address( info.mMeshletBuffer ),
            .mMaterials = address( info.mMaterialBuffer ),
            .mMaterialDeforms = address( info.mMaterialDeformBuffer ),
            .mPalettes = address( info.mPaletteBuffer ),
            .mDeformation = address( info.mDeformationBuffer ),
            .mWind = address( info.mWindBuffer ),
            .mShadowLods = address( info.mShadowLodBuffer ),
            .mInstanceCount = as<u32>( world.mInstances.size() ),
            .mWindEnabled = mFoliageWindEnabled ? 1u : 0u,
        };
        context.UploadValue( info.mSceneBuffer, 0, record );

        u32 coverage{};

        for ( const auto slot: world.mLiveInstances ) {
            coverage += ( world.mRecords[slot].mFlags & kGeometryAlphaMask ) != 0 ? 1u : 0u;
        }

        info.mCoverageInstanceCount = coverage;
        info.mHasStylizedContours = mHasStylizedContours;
    }

    auto GeometryModule::PrepareStreams( TransferContext &context, Blackboard &blackboard ) -> void {
        auto &view{ blackboard.Get<GeometryViewInfo>() };
        auto &world{ *mWorld };

        // Stream storage follows the world's draw table.
        const auto &table{ world.mCameraDraws };
        const auto drawCount{ as<u32>( table.mDraws.size() ) };

        for ( auto &list: view.mStreams ) {
            if ( !list.mCommands.mHandle ) {
                continue;
            }

            context.EnsureBufferCapacity( list.mCommands, eastl::max<usize>( usize{ drawCount } * 2 * sizeof( DrawIndexedIndirectCommand ), 64 ) );
            context.EnsureBufferCapacity( list.mInstances, eastl::max<usize>( usize{ table.mInstanceCapacity } * sizeof( u32 ), 64 ) );

            if ( mUseMeshShaders ) {
                context.EnsureBufferCapacity( list.mJobs, 2 * GetGeometryJobRegionBytes( table.mJobCapacity ) );
            }
        }

        view.mJobCapacity = table.mJobCapacity;

        if ( view.mHistory.mHandle && context.EnsureBufferCapacity( view.mHistory, eastl::max<usize>( world.mInstances.size() * sizeof( u32 ), 64 ) ) ) {
            mOcclusionHistoryValid = false;
        }

        SortBlendDraws();
        context.EnsureBufferCapacity( view.mBlendOrder, eastl::max<usize>( mBlendOrder.size() * sizeof( u32 ), 64 ) );

        if ( !mBlendOrder.empty() ) {
            context.Upload( view.mBlendOrder, 0, mBlendOrder.data(), mBlendOrder.size() * sizeof( u32 ) );
        }

        auto cullView{ BuildCullView( view.mOcclusion ) };
        cullView.mHiZFrame = view.mHiZFrame.mHandle ? context.GetAddress( view.mHiZFrame ) : 0;
        context.UploadValue( view.mCullView, 0, cullView );
    }

    // ------------------------------------------------------------------------------------
    // GeometryModule: camera culling
    // ------------------------------------------------------------------------------------

    auto GeometryModule::RegisterViewLists( FrameGraph &graph ) -> void {
        auto &view{ graph.GetOrCreate<GeometryViewInfo>() };
        view.mOcclusion = mOcclusionCullingEnabled;
        view.mIndirectCount = mIndirectCount;

        static constexpr eastl::array<core::cstr, kGeometryStreamCount> names{ "Final", "Seed", "Recovery" };

        for ( u32 stream{}; stream < ( mOcclusionCullingEnabled ? kGeometryStreamCount : 1u ); ++stream ) {
            auto &list{ view.mStreams[stream] };
            const eastl::string name{ eastl::string{ "Geometry" } + names[stream] };

            list.mCommands = CreateBuffer( graph, name + "_Commands", 65'536, rhi::BufferUsageFlagsBits::IndirectDraw );
            list.mInstances = CreateBuffer( graph, name + "_Instances", 65'536 );
            list.mCounts = CreateBuffer( graph, name + "_Counts", 8 * sizeof( u32 ), rhi::BufferUsageFlagsBits::IndirectDraw );

            if ( mUseMeshShaders ) {
                list.mJobs = CreateBuffer( graph, name + "_Jobs", 65'536, rhi::BufferUsageFlagsBits::IndirectDraw );
            }
        }

        view.mCullView = CreateBuffer( graph, "GeometryCullView", sizeof( GeometryCullView ) );
        view.mStatistics = CreateBuffer( graph, "GeometryCullStatistics", kGeometryCullStatisticCount * sizeof( u32 ) );
        view.mStatisticsReadback = graph.Create( FGBufferDescription{}
            .SetName( "GeometryCullStatistics_Readback" )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( kGeometryCullStatisticCount * sizeof( u32 ) )
            .SetHeapType( rhi::HeapType::eReadback ) );
        view.mBlendOrder = CreateBuffer( graph, "GeometryBlendOrder", 65'536 );

        if ( mOcclusionCullingEnabled ) {
            view.mHistory = CreateBuffer( graph, "GeometryVisibilityHistory", 65'536 );
            view.mHiZFrame = CreateBuffer( graph, "GeometryHiZFrame", sizeof( GeometryHiZFrame ) );
        }

    }

    auto GeometryModule::RegisterCameraCulling( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        RegisterViewLists( graph );

        mResetPipeline = CreatePipeline( graph, "GeometryCullReset_Pipeline", "GeometryCullReset_Comp.slang" );
        mCullPipeline = CreatePipeline( graph, "GeometryCull_Pipeline", "GeometryCull_Comp.slang" );
        mFinalizePipeline = CreatePipeline( graph, "GeometryCullFinalize_Pipeline", "GeometryCullFinalize_Comp.slang" );

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto &view{ graph.GetData<GeometryViewInfo>() };

        // Stream storage, blend order and the cull view of this camera.
        {
            auto task{ FGTask::Transfer( "GeometryPrepareView" ) };
            task.CopyDestination( view.mCullView ).CopyDestination( view.mBlendOrder );

            for ( const auto &list: view.mStreams ) {
                if ( list.mCommands.mHandle ) {
                    task.CopyDestination( list.mCommands ).CopyDestination( list.mInstances );
                }
            }

            if ( view.mHistory.mHandle ) {
                task.CopyDestination( view.mHistory );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                PrepareStreams( context, blackboard );
            } ) );
        }

        // Reset every stream this view uses.
        {
            auto task{ FGTask::Compute( "GeometryReset" ) };
            task.Reads( scene.mCameraDrawBuffer ).Writes( view.mStatistics );

            for ( const auto &list: view.mStreams ) {
                if ( list.mCommands.mHandle ) {
                    task.Writes( list.mCommands ).Writes( list.mCounts );
                }
            }

            graph.AddTask( task.Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<GeometrySceneInfo>() };
                const auto &view{ blackboard.Get<GeometryViewInfo>() };
                const auto drawCount{ as<u32>( info.mCameraDraws->mDraws.size() ) };

                context.Bind( mResetPipeline );

                for ( const auto &list: view.mStreams ) {
                    if ( !list.mCommands.mHandle ) {
                        continue;
                    }

                    // The first stream's reset also clears the frame's culling counters.
                    const bool first{ &list == &view.mStreams.front() };

                    context.SetParameters( ResetPushConstants{
                        .mDraws = context.GetAddress( info.mCameraDrawBuffer ),
                        .mCommands = context.GetAddress( list.mCommands ),
                        .mCounts = context.GetAddress( list.mCounts ),
                        .mStatistics = first ? context.GetAddress( view.mStatistics ) : 0,
                        .mDrawCount = drawCount,
                        .mCommandStride = drawCount * 2,
                        .mInstanceStride = 0,
                        .mCountStride = 8,
                    } );
                    context.Dispatch( eastl::max( GetGroupCount( drawCount, kGeometryCullGroupSize ), 1u ), 1, 1 );
                }
            } ) );
        }

        if ( mOcclusionCullingEnabled ) {
            RegisterCull( graph, "GeometryCullSeed", GeometryStream::eSeed, false );
            RegisterFinalize( graph, GeometryStream::eSeed );
        }
        else {
            RegisterCull( graph, "GeometryCull", GeometryStream::eFinal, false );
            RegisterFinalize( graph, GeometryStream::eFinal );
            RegisterCullStatistics( graph );
        }
    }

    auto GeometryModule::RegisterCullStatistics( FrameGraph &graph ) -> void {
        const auto &view{ graph.GetData<GeometryViewInfo>() };

        // Nothing in the graph reads the copy: keep the pass from being culled.
        graph.AddTask( FGTask::Transfer( "GeometryCullStatistics_Copy" )
            .CopySource( view.mStatistics )
            .CopyDestination( view.mStatisticsReadback )
            .KeepAlive()
            .Executes( []( TransferContext &context, Blackboard &blackboard ) {
                const auto &view{ blackboard.Get<GeometryViewInfo>() };
                context.CopyBuffer( view.mStatistics, view.mStatisticsReadback );
            } ) );

        graph.RegisterReadback( []( Blackboard &blackboard, const FGResourceManager &manager ) {
            auto &view{ blackboard.Get<GeometryViewInfo>() };
            const auto *counts{ static_cast<const u32 *>( manager.GetBufferMappedAddress( view.mStatisticsReadback ) ) };

            if ( !counts ) {
                return;
            }

            view.mCullCounts = GeometryCullCounts{
                .mCandidates = counts[as<usize>( GeometryCullStatistic::eCandidates )],
                .mInside = counts[as<usize>( GeometryCullStatistic::eInside )],
                .mOccluded = counts[as<usize>( GeometryCullStatistic::eOccluded )],
                .mVisible = counts[as<usize>( GeometryCullStatistic::eVisible )],
                .mValid = true,
            };
        }, true );
    }

    auto GeometryModule::RegisterCull( FrameGraph &graph, eastl::string_view name, GeometryStream stream, bool finalCull ) -> void {
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto &view{ graph.GetData<GeometryViewInfo>() };
        const auto &list{ view.mStreams[as<usize>( stream )] };

        // The camera's last cull counts: the final cull, or the only one without occlusion.
        const bool counts{ finalCull || !view.mOcclusion };

        auto task{ FGTask::Compute( name ) };
        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );
        task.Reads( scene.mCameraDrawBuffer )
            .Reads( view.mCullView )
            .ReadsWrites( list.mCommands )
            .Writes( list.mInstances );

        if ( counts ) {
            task.ReadsWrites( view.mStatistics );
        }

        if ( mUseMeshShaders ) {
            task.Writes( list.mJobs ).ReadsWrites( list.mCounts );
        }

        if ( view.mHistory.mHandle ) {
            task.ReadsWrites( view.mHistory );
        }

        if ( finalCull ) {
            const auto &recovery{ view.mStreams[as<usize>( GeometryStream::eRecovery )] };
            task.ReadsWrites( recovery.mCommands )
                .Writes( recovery.mInstances )
                .Reads( view.mHiZFrame );

            if ( mUseMeshShaders ) {
                task.Writes( recovery.mJobs ).ReadsWrites( recovery.mCounts );
            }

            for ( u32 level{}; level < view.mHiZLevelCount; ++level ) {
                task.Reads( view.mHiZLevels[level] );
            }
        }

        graph.AddTask( task.Executes( [this, stream, finalCull, counts]( ComputeContext &context, Blackboard &blackboard ) {
            const auto &info{ blackboard.Get<GeometrySceneInfo>() };
            const auto &view{ blackboard.Get<GeometryViewInfo>() };
            const auto &list{ view.mStreams[as<usize>( stream )] };
            const auto &recovery{ view.mStreams[as<usize>( GeometryStream::eRecovery )] };
            const auto slots{ info.mInstanceSlotCount };

            if ( slots == 0 || !info.mMeshesVisible ) {
                return;
            }

            const auto address{ [&]( FGBufferHandle handle ) {
                return handle.mHandle ? context.GetAddress( handle ) : u64{};
            } };
            const auto drawCount{ as<u32>( info.mCameraDraws->mDraws.size() ) };
            const u32 mode{ !view.mOcclusion ? kCullModeCamera : finalCull ? kCullModeFinal : kCullModeSeed };

            context.Bind( mCullPipeline );
            context.SetParameters( CullPushConstants{
                .mScene = address( info.mSceneBuffer ),
                .mViews = address( view.mCullView ),
                .mDraws = address( info.mCameraDrawBuffer ),
                .mCommands = address( list.mCommands ),
                .mInstances = address( list.mInstances ),
                .mRecovery = finalCull ? address( recovery.mCommands ) : 0,
                .mRecoveryInstances = finalCull ? address( recovery.mInstances ) : 0,
                .mHistory = address( view.mHistory ),
                .mJobs = mUseMeshShaders ? address( list.mJobs ) : 0,
                .mJobCounts = mUseMeshShaders ? address( list.mCounts ) + 4 * sizeof( u32 ) : 0,
                .mRecoveryJobs = mUseMeshShaders && finalCull ? address( recovery.mJobs ) : 0,
                .mRecoveryJobCounts = mUseMeshShaders && finalCull ? address( recovery.mCounts ) + 4 * sizeof( u32 ) : 0,
                .mStatistics = counts ? address( view.mStatistics ) : 0,
                .mSlotCount = slots,
                .mMode = mode,
                .mCommandStride = drawCount * 2,
                .mJobCapacity = view.mJobCapacity,
            } );
            context.Dispatch( GetGroupCount( slots, kGeometryCullGroupSize ), 1, 1 );

            if ( finalCull ) {
                mOcclusionHistoryValid = true;
            }
        } ) );
    }

    auto GeometryModule::RegisterFinalize( FrameGraph &graph, GeometryStream stream ) -> void {
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto &view{ graph.GetData<GeometryViewInfo>() };
        const auto &list{ view.mStreams[as<usize>( stream )] };
        static constexpr eastl::array<core::cstr, kGeometryStreamCount> names{ "GeometryFinalize", "GeometryFinalizeSeed", "GeometryFinalizeRecovery" };

        auto task{ FGTask::Compute( names[as<usize>( stream )] ) };
        task.Reads( scene.mCameraDrawBuffer )
            .Reads( view.mBlendOrder )
            .Reads( view.mCullView )
            .ReadsWrites( list.mCommands )
            .ReadsWrites( list.mCounts );

        if ( mUseMeshShaders ) {
            task.ReadsWrites( list.mJobs );
        }

        graph.AddTask( task.Executes( [this, stream]( ComputeContext &context, Blackboard &blackboard ) {
            const auto &info{ blackboard.Get<GeometrySceneInfo>() };
            const auto &view{ blackboard.Get<GeometryViewInfo>() };
            const auto &list{ view.mStreams[as<usize>( stream )] };
            const auto &table{ *info.mCameraDraws };
            const auto drawCount{ as<u32>( table.mDraws.size() ) };

            if ( drawCount == 0 && !mUseMeshShaders ) {
                return;
            }

            context.Bind( mFinalizePipeline );
            context.SetParameters( FinalizePushConstants{
                .mDraws = context.GetAddress( info.mCameraDrawBuffer ),
                .mCommands = context.GetAddress( list.mCommands ),
                .mCounts = context.GetAddress( list.mCounts ),
                .mBlendOrder = context.GetAddress( view.mBlendOrder ),
                .mJobCounts = mUseMeshShaders ? context.GetAddress( list.mCounts ) + 4 * sizeof( u32 ) : 0,
                .mJobs = mUseMeshShaders ? context.GetAddress( list.mJobs ) : 0,
                .mCullView = context.GetAddress( view.mCullView ),
                .mSegments = uint4{ table.mFirstDraw[0], table.mFirstDraw[1], table.mFirstDraw[2], table.mFirstDraw[3] },
                .mDrawCount = drawCount,
                .mCommandStride = drawCount * 2,
                .mFlags = ( view.mIndirectCount ? kFinalizeCompactBit : 0u ) | kFinalizeBlendOrderBit,
                .mJobCapacity = view.mJobCapacity,
                .mJobFlags = view.mOcclusion && stream != GeometryStream::eSeed && !mCullingDebugCamera ? kGeometryJobHiZBit : 0u,
            } );
            context.Dispatch( eastl::max( GetGroupCount( drawCount, kGeometryCullGroupSize ), 1u ), 1, 1 );
        } ) );
    }

    auto GeometryModule::RegisterHiZ( FrameGraph &graph, uint2 size ) -> void {
        auto &view{ graph.GetOrCreate<GeometryViewInfo>() };
        mHiZPipeline = CreatePipeline( graph, "GeometryHiZBuild_Pipeline", "GeometryHiZBuild_Comp.slang" );

        auto sourceSize{ size };
        auto levelSize{ size };

        // One texture per level keeps every reduction dependency explicit in the graph.
        for ( u32 level{}; level < kGeometryHiZMaxLevels; ++level ) {
            view.mHiZLevels[level] = graph.Create( FGTextureDescription{}
                .SetName( string::Format( "GeometryHiZ_Level{}", level ) )
                .SetWidth( levelSize.x )
                .SetHeight( levelSize.y )
                .SetFormat( rhi::Format::eR32_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );

            const auto source{ level == 0 ? graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget : view.mHiZLevels[level - 1] };
            const auto target{ view.mHiZLevels[level] };

            graph.AddTask( FGTask::Compute( string::Format( "GeometryHiZ_Build{}", level ) )
                .Reads( source )
                .Writes( target )
                .Executes( [this, source, target, sourceSize, levelSize, level]( ComputeContext &context, Blackboard & ) {
                    struct Parameters {
                        u32 mSource{};
                        u32 mTarget{};
                        uint2 mSourceSize{};
                        uint2 mTargetSize{};
                        u32 mCopy{};
                    };

                    context.Bind( mHiZPipeline );
                    context.SetParameters( Parameters{
                        .mSource = context.GetSRV( source ),
                        .mTarget = context.GetUAV( target ),
                        .mSourceSize = sourceSize,
                        .mTargetSize = levelSize,
                        .mCopy = level == 0 ? 1u : 0u,
                    } );
                    context.Dispatch( GetGroupCount( levelSize.x, kHiZBuildGroupSize ), GetGroupCount( levelSize.y, kHiZBuildGroupSize ), 1 );
                } ) );

            view.mHiZLevelCount = level + 1;

            if ( levelSize.x == 1 && levelSize.y == 1 ) {
                break;
            }

            sourceSize = levelSize;
            levelSize = ( levelSize + 1u ) / 2u;
        }

        auto task{ FGTask::Transfer( "GeometryHiZFrame_Upload" ) };
        task.CopyDestination( view.mHiZFrame );

        graph.AddTask( task.Executes( [this, size]( TransferContext &context, Blackboard &blackboard ) {
            const auto &view{ blackboard.Get<GeometryViewInfo>() };
            GeometryHiZFrame frame{
                .mViewProjection = mCamera ? mCamera->GetViewProjection() : float4x4{ 1.0f },
                .mDimensions = size,
                .mLevelCount = view.mHiZLevelCount,
                .mEnabled = mCamera && !mCullingDebugCamera ? 1u : 0u,
            };

            for ( u32 level{}; level < view.mHiZLevelCount; ++level ) {
                frame.mLevels[level] = context.GetSRV( view.mHiZLevels[level] );
            }

            context.UploadValue( view.mHiZFrame, 0, frame );
        } ) );
    }

    auto GeometryModule::RegisterOcclusionCulling( FrameGraph &graph, rhi::RenderResolution resolution ) -> void {
        if ( !mOcclusionCullingEnabled ) {
            return;
        }

        const auto dimensions{ rhi::InferDimensions( resolution ) };
        RegisterHiZ( graph, uint2{ dimensions.first, dimensions.second } );
        RegisterCull( graph, "GeometryCullFinal", GeometryStream::eFinal, true );
        RegisterFinalize( graph, GeometryStream::eFinal );
        RegisterFinalize( graph, GeometryStream::eRecovery );
        RegisterCullStatistics( graph );
    }
}// namespace mikoto::renderer
