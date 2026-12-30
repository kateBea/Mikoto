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

// Per-view geometry: scene binding, material descriptors, uploads, camera culling ( frustum, two-phase Hi-Z occlusion ) and the light-view batches.
//
// Pass order of a view:
//
//   ( the world graph uploaded the world, sampled its wind and deformed it: GeometryScene.cc )
//   GeometryUpload       transfer   view material table, scene record, cull view, blend order
//   GeometryReset        compute    command templates for each stream
//   GeometryCull[Seed]   compute    instances -> instanced draws ( or meshlet jobs )
//   GeometryFinalize     compute    compaction, blend order, task dispatch arguments
//   ( seed depth )
//   GeometryHiZ*         compute    depth pyramid
//   GeometryCullFinal    compute    final + recovery streams, visibility history

#include <bit>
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

#include <Scene/Component.hh>
#include <Renderer/VirtualGeometry/ViewScale.hh>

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
        u64 mPartitions{};
        u64 mJobs{};
        u64 mJobCounts{};
        u64 mRecoveryJobs{};
        u64 mRecoveryJobCounts{};
        u64 mStatistics{};
        u64 mImpostors{};
        u32 mPadding{};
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

    static auto GetHiZLevels( const uint2 &size ) -> u32 {
        return static_cast<u32>( std::bit_width( eastl::max( size.x, size.y ) ) );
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
                  scene.mMaterialBuffer, scene.mMaterialDeformBuffer, scene.mPaletteBuffer, scene.mDeformationBuffer, scene.mWindBuffer, scene.mImpostorBuffer,
                  scene.mVirtualMeshBuffer, scene.mVirtualGroupBuffer, scene.mVirtualPageBuffer, scene.mVirtualPartBuffer } ) {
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
            if ( stream != GeometryStream::eSeed && view.mHiZ.mHandle ) {
                task.Reads( FGPipelineStage::eTaskShader, view.mHiZ );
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

    auto GeometryViewBatch::Register( FrameGraph &graph, eastl::string_view name, eastl::string_view group, u32 maxViews, GeometryDrawSet set, FGBufferHandle after ) -> void {
        mName = name;
        mPassGroup.assign( group.data(), group.size() );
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

        mPartitions.Create( graph, mName, mPassGroup );

        const auto resetPipeline{ CreatePipeline( graph, mName + "_ResetPipeline", "GeometryCullReset_Comp.slang" ) };
        const auto cullPipeline{ CreatePipeline( graph, mName + "_CullPipeline", "GeometryCull_Comp.slang" ) };
        const auto finalizePipeline{ CreatePipeline( graph, mName + "_FinalizePipeline", "GeometryCullFinalize_Comp.slang" ) };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        auto upload{ FGTask::Transfer( mName + "_Upload", mPassGroup ) };
        upload.CopyDestination( mViewBuffer )
            .CopyDestination( mCommands )
            .CopyDestination( mInstances );
        mPartitions.UsePrepare( upload );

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
                mPartitions.Prepare( context, info.mPartitionCount, info.mMeshesVisible ? as<u32>( mViews.size() ) : 0u );

                if ( !mViews.empty() ) {
                    context.Upload( mViewBuffer, 0, mViews.data(), mViews.size() * sizeof( GeometryCullView ) );
                }
            } ) );

        const auto drawBuffer{ set == GeometryDrawSet::eLight ? scene.mLightDrawBuffer : scene.mCameraDrawBuffer };

        graph.AddTask( FGTask::Compute( mName + "_Reset", mPassGroup )
            .Reads( drawBuffer )
            .Writes( mCommands )
            .Writes( mCounts )
            .RunsWhen( mCondition )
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

        mPartitions.Register( graph, PartitionCullingDescription{
            .mViews = mViewBuffer,
            .mViewStride = sizeof( GeometryCullView ),
            .mReads = { mReads.data(), mReads.size() },
            .mCondition = mCondition,
        } );

        auto task{ FGTask::Compute( mName + "_Cull", mPassGroup ) };
        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );
        mPartitions.Use( task );
        task.Reads( drawBuffer )
            .Reads( scene.mLodBuffer )
            .Reads( mViewBuffer )
            .ReadsWrites( mCommands )
            .Writes( mInstances );

        for ( const auto buffer: mReads ) {
            task.Reads( buffer );
        }

        graph.AddTask( task.RunsWhen( mCondition )
            .Executes( [this, cullPipeline]( ComputeContext &context, Blackboard &blackboard ) {
            const auto &info{ blackboard.Get<GeometrySceneInfo>() };

            if ( mViews.empty() || mDrawCount == 0 || !info.mMeshesVisible ) {
                return;
            }

            context.Bind( cullPipeline );
            context.SetParameters( CullPushConstants{
                .mScene = context.GetAddress( info.mSceneBuffer ),
                .mViews = context.GetAddress( mViewBuffer ),
                .mDraws = context.GetAddress( GetDrawBuffer( info ) ),
                .mCommands = context.GetAddress( mCommands ),
                .mInstances = context.GetAddress( mInstances ),
                .mPartitions = mPartitions.GetList( context ),
                .mMode = mSet == GeometryDrawSet::eLight ? kCullModeLight : kCullModeView,
                .mCommandStride = mDrawCount * 2,
            } );
            mPartitions.Dispatch( context );
        } ) );

        graph.AddTask( FGTask::Compute( mName + "_Finalize", mPassGroup )
            .Reads( drawBuffer )
            .ReadsWrites( mCommands )
            .ReadsWrites( mCounts )
            .RunsWhen( mCondition )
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

    auto GeometryViewBatch::SetReads( const eastl::span<const FGBufferHandle> buffers ) -> void {
        mReads.assign( buffers.begin(), buffers.end() );
    }

    auto GeometryViewBatch::SetCondition( eastl::function<bool()> condition ) -> void {
        mCondition = eastl::move( condition );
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
            mClusterCulling.SetWorld( mWorld );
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

    auto GeometryModule::SetFilmShift( const float4x4 &shift ) -> void {
        mFilmShift = shift;
    }

    auto GeometryModule::GetImpostors() const -> eastl::span<const asset::ImpostorHandle> {
        return mWorld ? eastl::span<const asset::ImpostorHandle>{ mWorld->mImpostors.data(), mWorld->mImpostors.size() } : eastl::span<const asset::ImpostorHandle>{};
    }

    auto GeometryModule::SetVirtualGeometryEnabled( bool enabled ) -> void {
        mVirtualGeometryEnabled = enabled;
    }

    auto GeometryModule::SetPlantClustersEnabled( bool enabled ) -> void {
        mPlantClustersEnabled = enabled;
    }

    auto GeometryModule::SetComputeClustersEnabled( bool enabled ) -> void {
        mComputeClustersEnabled = enabled;
    }

    auto GeometryModule::SetMaskClustersEnabled( bool enabled ) -> void {
        mMaskClustersEnabled = enabled;
    }

    auto GeometryModule::AreMaskClustersEnabled() const -> bool {
        return mMaskClustersEnabled;
    }

    auto GeometryModule::GetCameraView() const -> GeometryCullView {
        return BuildCullView( false );
    }

    // As IsVirtualInstance in base/Geometry_Types.slang.
    auto GeometryModule::HasMaskClusters( const u32 slot ) const -> bool {
        const auto &record{ mWorld->mRecords[slot] };
        const bool isLeftOut{ ( record.mFlags & kGeometryWindBit ) != 0 && !mPlantClustersEnabled };
        return mMaskClustersEnabled && ( record.mFlags & kGeometryVirtualBit ) != 0 && !isLeftOut && mWorld->mArena.GetRecord( record.mMesh ).mVirtualMesh != 0;
    }

    auto GeometryModule::SetClusterMemoryShare( f32 share ) -> void {
        if ( mWorld ) {
            mWorld->mClusters.SetMemoryShare( share );
        }
    }

    auto GeometryModule::SetImpostorsEnabled( bool enabled ) -> void {
        mImpostorsEnabled = enabled;
    }

    auto GeometryModule::SetMaterialMipBias( const f32 mips ) -> void {
        mMaterialMipBias = mips;
    }

    auto GeometryModule::SetOcclusionCullingEnabled( bool enabled ) -> void {
        mOcclusionHistoryValid &= mOcclusionCullingEnabled == enabled;
        mOcclusionCullingEnabled = enabled;
    }

    auto GeometryModule::SetLevelsOfDetail( f32 maximumError, uint2 size, bool frozen ) -> void {
        mLodError = maximumError;
        mLodSize = size;

        if ( frozen && !mLodsFrozen && mCamera ) {
            mFrozenViewProjection = mCamera->GetViewProjection();
        }

        mLodsFrozen = frozen && ( mLodsFrozen || mCamera );
    }

    auto GeometryModule::SetForcedLevel( const eastl::optional<u32> level ) -> void {
        mForcedLevel = level;
    }

    auto GeometryModule::SetMeshesVisible( bool visible ) -> void {
        mMeshesVisible = visible;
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

    auto GeometryModule::FollowsExposure() const -> bool {
        return mFollowsExposure;
    }

    auto GeometryModule::GetSharedMaterialCount() const -> usize {
        return mWorld ? mWorld->mMaterialSlots.size() : 0;
    }

    auto GeometryModule::HasStandIns() const -> bool {
        return mWorld && mWorld->mHasStandIns;
    }

    auto GeometryModule::GetContentRevision() const -> u64 {
        return mWorld ? mWorld->mContentRevision + mMaterialContentRevision : 0;
    }

    auto GeometryModule::FindMeshAllocation( const MeshRenderData *mesh ) const -> const GeometryMeshAllocation * {
        return mWorld ? mWorld->mArena.Find( mesh ) : nullptr;
    }

    auto GeometryModule::GetResidentMesh( const MeshRenderDataHandle &mesh ) const -> MeshRenderDataHandle {
        const auto *allocation{ FindMeshAllocation( mesh.GetPtr() ) };
        return allocation ? mWorld->mArena.GetSource( allocation->mSlot ) : mesh;
    }

    auto GeometryModule::GetGeometryLayoutRevision() const -> u64 {
        return mWorld ? mWorld->mArena.GetLayoutRevision() : 0;
    }

    auto GeometryModule::UseRayClusters() -> void {
        if ( mWorld ) {
            mWorld->mClusters.KeepAlive();
            mWorld->mRayClusters.KeepAlive();
        }
    }

    auto GeometryModule::RequestClusters( const eastl::span<const u32> groups ) -> void {
        if ( mWorld ) {
            mWorld->mClusters.Request( groups );
        }
    }

    auto GeometryModule::RequestClusterDetail( const u32 virtualMesh, const f32 error ) -> void {
        if ( mWorld ) {
            mWorld->mClusters.RequestDetail( virtualMesh, error );
            mWorld->mRayClusters.WantDetail( virtualMesh, error );
        }
    }

    auto GeometryModule::FindRayClusters( const MeshRenderData *mesh ) const -> eastl::optional<RayClusterMesh> {
        const auto *allocation{ FindMeshAllocation( mesh ) };
        const auto number{ allocation ? mWorld->mArena.GetVirtualMesh( allocation->mSlot ) : 0u };

        // Zero stands for none.
        if ( number == 0 ) {
            return {};
        }

        const RayClusterMesh found{
            .mVirtualMesh = number - 1,
            .mSerial = mWorld->mClusters.GetMeshSerial( number - 1 ),
        };
        return mWorld->mRayClusters.GetStructure( found.mVirtualMesh, found.mSerial ) ? eastl::optional<RayClusterMesh>{ found } : eastl::optional<RayClusterMesh>{};
    }

    auto GeometryModule::GetRayClusters() const -> const VirtualRayGeometry * {
        return mWorld ? &mWorld->mRayClusters : nullptr;
    }

    auto GeometryModule::GetAllowedError() const -> float2 {
        const auto view{ BuildCullView( false ) };
        const auto scale{ GetViewScale( view ) };
        const auto error{ scale.mPixelScale > 0.0f ? mLodError / scale.mPixelScale : 0.0f };
        return scale.mEye.w != 0.0f ? float2{ error, 0.0f } : float2{ 0.0f, error };
    }

    auto GeometryModule::GetClusterErrorScale() const -> f32 {
        return mWorld ? mWorld->mClusters.GetErrorScale() : 1.0f;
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

    auto GeometryModule::FindInstancesOnRay( const float3 &origin, const float3 &direction, eastl::vector<entt::entity> &entities ) const -> void {
        if ( !mWorld ) {
            return;
        }

        const auto inverse{ 1.0f / direction };// infinite along an axis the ray doesn't move on

        for ( const auto slot: mWorld->mLiveInstances ) {
            const auto &record{ mWorld->mRecords[slot] };

            // The slab test: the ray is inside the box between its last entry and its first exit.
            const auto first{ ( record.mCenter - record.mExtent - origin ) * inverse };
            const auto second{ ( record.mCenter + record.mExtent - origin ) * inverse };
            const auto entry{ glm::min( first, second ) };
            const auto exit{ glm::max( first, second ) };
            const auto last{ glm::max( glm::max( entry.x, entry.y ), glm::max( entry.z, 0.0f ) ) };
            const bool crosses{ last <= glm::min( exit.x, glm::min( exit.y, exit.z ) ) };

            if ( crosses || ( record.mFlags & kGeometryCullableBit ) == 0 ) {
                entities.push_back( mWorld->mInstances[slot].mEntity );
            }
        }
    }

    auto GeometryModule::GetInstanceDraw( u32 slot, u32 firstInstance ) const -> DrawIndexedIndirectCommand {
        const auto &mesh{ mWorld->mArena.GetRecord( mWorld->mRecords[slot].mMesh ) };
        return DrawIndexedIndirectCommand{
            .mIndexCount = mesh.mIndexCount,
            .mInstanceCount = 1,
            .mFirstIndex = mesh.mFirstIndex,
            .mFirstInstance = firstInstance,
        };
    }

    // ------------------------------------------------------------------------------------
    // GeometryModule: scene registration
    // ------------------------------------------------------------------------------------

    auto GeometryModule::RegisterScene( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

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
        const auto importClusters{ [&]( eastl::string_view name, auto member ) {
            return graph.ImportBuffer( name, [this, member] {
                return mWorld->mClusters.*member;
            } );
        } };

        // World storage: shared by every view of the world, created on first import.
        info.mAttributeBuffer = importArena( "GeometryAttributeArena", &GeometryArena::mAttributes );
        info.mIndexBuffer = importArena( "GeometryIndexArena", &GeometryArena::mIndices );
        info.mMeshBuffer = importArena( "GeometryMeshTable", &GeometryArena::mMeshTable );
        info.mLodBuffer = importArena( "GeometryLodTable", &GeometryArena::mLodTable );
        info.mMeshletBuffer = mUseMeshShaders ? importArena( "GeometryMeshletArena", &GeometryArena::mMeshlets ) : FGBufferHandle{};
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
            .SetMipBias( mMaterialMipBias )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat )
            .SetBorderColor( rhi::kColorWhite ) );
    }

    auto GeometryModule::RegisterSceneUpload( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<GeometrySceneInfo>() };
        // The world graph uploads the world tables; a view uploads its materials and scene record.
        auto task{ FGTask::Transfer( "GeometryUpload", kPassGroup ) };
        task.CopyDestination( info.mMaterialBuffer ).CopyDestination( info.mSceneBuffer );

        graph.AddTask( task.Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
            PrepareView( context, blackboard );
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

        if ( mVirtualGeometryEnabled || mMaskClustersEnabled ) {
            world->mClusters.KeepAlive();
        }

        world->mMeshDetail.Request( this, BuildCullView( false ) );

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
        info.mBehindHairDraws = &mWorld->mBehindHairDraws;
        info.mInstanceSlotCount = as<u32>( mWorld->mInstances.size() );
        info.mPartitionCount = mWorld->mPartitions.GetCount();
        info.mCoverageInstanceCount = mWorld->mCoverageCount;
        info.mWindCount = as<u32>( mWorld->mWindInstances.size() );
        info.mMeshesVisible = mMeshesVisible && mScene;

        // From elsewhere one would look at the backs that were left out.
        mClusterCulling.SetSkipsTurned( !mCullingDebugCamera && !mLodsFrozen );

        // What some material asks for a pass of its own: known here, so without any the pass does not run.
        mHasStylizedContours = false;
        mHasAnime = false;
        mFollowsExposure = false;
        mHasAfterDepthOfField = false;

        for ( const auto &material: mWorld->mMaterials ) {
            mHasStylizedContours |= material.mSource && material.mHasContours;
            mHasAnime |= material.mSource && material.mIsAnime;
            mFollowsExposure |= material.mSource && material.mFollowsExposure;
            mHasAfterDepthOfField |= material.mSource && material.mAfterDepthOfField;
        }

        info.mHasStylizedContours = mHasStylizedContours;
        info.mHasAnime = mHasAnime;
        info.mFollowsExposure = mFollowsExposure;
        info.mHasAfterDepthOfField = mHasAfterDepthOfField;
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
            mPackedMaterials.assign( count, PackedMaterial{} );

            for ( u32 slot{}; slot < count; ++slot ) {
                mDirtyMaterials.push_back( slot );
            }

            // Force the comparison below to rewrite every row.
            for ( auto &row: mMaterials ) {
                GetMaterialTexture( row, material::MapType::eBaseColor ) = std::numeric_limits<i32>::min();
            }
        }

        mFrameTextures.clear();

        for ( u32 slot{}; slot < count; ++slot ) {
            const auto &state{ world.mMaterials[slot] };

            if ( !state.mSource ) {
                continue;
            }

            auto *surface{ const_cast<material::SurfaceMaterial *>( state.mSurface ) };

            // Only textures that stream, graphs and screens change without a new revision.
            const PackedMaterial packed{ .mSurface = surface, .mRevision = state.mRevision };
            const bool isRestless{ state.mHasGraph || state.mScreen || surface->HasStreamedTextures() };

            if ( !isRestless && mPackedMaterials[slot] == packed ) {
                continue;
            }

            mPackedMaterials[slot] = packed;

            if ( residency ) {
                surface->UpdateTextureResidency();
            }

            auto material{ state.mParameters };
            material.mGraph = mGraphBindings[slot];

            if ( material.mGraph.mProgram ) {
                material.mGraph.mProgram += programAddress - 1;
            }

            PackMaterialTextures( *surface, material, [&]( material::MapType type ) {
                return PushTexture( context, surface->GetTexture( type ) );
            } );
            ApplyTextureStreaming( *surface, material );

            // A screen's picture goes on top of its surface material.
            if ( state.mScreen ) {
                const auto &screen{ *state.mScreen };
                const auto picture{ screen.mPicture->HasPicture() ? screen.mPicture->GetTexture() : rhi::TextureHandle{} };

                ApplyVideoMaterial( material, VideoMaterialPacking{
                    .mMaterial = screen.mMaterial,
                    .mTexture = PushTexture( context, picture ),
                    .mSize = picture ? uint2{ picture->GetWidth(), picture->GetHeight() } : uint2{},
                    .mFade = screen.mFade,
                } );
            }

            FinishMaterialInfo( material );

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

        for ( u32 rank{}; rank < count; ++rank ) {
            const auto &record{ mWorld->mRecords[mWorld->mBlendSlots[rank]] };
            const auto center{ view * float4{ record.mCenter, 1.0f } };
            const f32 depth{ center.z != 0.0f ? -center.z : 0.0f };
            const auto bits{ eastl::bit_cast<u32>( depth ) };
            const auto ascending{ bits ^ ( ( bits & 0x80000000u ) ? 0xFFFFFFFFu : 0x80000000u ) };
            mBlendKeys[rank] = ( u64{ ascending ^ 0xFFFFFFFFu } << 32 ) | record.mObjectID;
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
            view.mViewProjection = mLodsFrozen ? mFrozenViewProjection : camera->GetViewProjection();
        }

        view.mWidth = mLodSize.x;
        view.mHeight = mLodSize.y;
        view.mLodError = mLodError;
        view.mForcedLevel = mForcedLevel ? *mForcedLevel + 1 : 0;

        view.mFlags = camera && mFrustumCullingEnabled ? kGeometryCullFrustumBit : 0u;
        view.mFlags |= mStaticActorsOnly ? kGeometryCullStaticActorsBit : 0u;
        view.mFlags |= camera && ( mLodError > 0.0f || mForcedLevel ) ? kGeometryCullLodBit : 0u;
        view.mFlags |= mPlantClustersEnabled ? kGeometryCullPlantsBit : 0u;
        view.mFlags |= mImpostorsEnabled && !mWorld->mImpostorPlacements.empty() ? kGeometryCullCardsBit : 0u;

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
            .mLods = address( info.mLodBuffer ),
            .mInstanceCount = as<u32>( world.mInstances.size() ),
            .mFrame = ++mViewFrame,
            .mPartitions = address( info.mPartitionBuffer ),
            .mPartitionSlots = address( info.mPartitionSlotBuffer ),
            .mImpostors = address( info.mImpostorBuffer ),
            .mVirtualMeshes = address( info.mVirtualMeshBuffer ),
            .mVirtualNodes = address( info.mVirtualNodeBuffer ),
            .mVirtualGroups = address( info.mVirtualGroupBuffer ),
            .mVirtualPages = address( info.mVirtualPageBuffer ),
            .mVirtualParts = address( info.mVirtualPartBuffer ),
        };
        context.UploadValue( info.mSceneBuffer, 0, record );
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

        // No cards yet.
        static constexpr eastl::array<u32, 4> kNoCards{ kImpostorCardVertices, 0, 0, 0 };
        static_assert( sizeof( kNoCards ) == kGeometryImpostorHeaderBytes );

        const auto cards{ world.mImpostorPlacements.empty() ? usize{ 1 } : world.mInstances.size() };
        context.EnsureBufferCapacity( view.mImpostors, kGeometryImpostorHeaderBytes + cards * sizeof( u32 ) );
        context.Upload( view.mImpostors, 0, kNoCards.data(), sizeof( kNoCards ) );

        view.mJobCapacity = table.mJobCapacity;

        if ( view.mHistory.mHandle && context.EnsureBufferCapacity( view.mHistory, eastl::max<usize>( world.mInstances.size() * sizeof( u32 ), 64 ) ) ) {
            mOcclusionHistoryValid = false;
        }

        const auto partitions{ mMeshesVisible ? world.mPartitions.GetCount() : 0u };
        mFirstPartitions.Prepare( context, partitions, 1 );

        if ( view.mOcclusion ) {
            mFinalPartitions.Prepare( context, partitions, 1 );
        }

        SortBlendDraws();
        context.EnsureBufferCapacity( view.mBlendOrder, eastl::max<usize>( mBlendOrder.size() * sizeof( u32 ), 64 ) );

        if ( !mBlendOrder.empty() ) {
            context.Upload( view.mBlendOrder, 0, mBlendOrder.data(), mBlendOrder.size() * sizeof( u32 ) );
        }

        auto cullView{ BuildCullView( view.mOcclusion ) };
        cullView.mHiZFrame = view.mHiZFrame.mHandle ? context.GetAddress( view.mHiZFrame ) : 0;
        cullView.mHistory = view.mHistory.mHandle ? context.GetAddress( view.mHistory ) : 0;
        cullView.mFlags |= view.mClusters ? kGeometryCullVirtualBit : 0u;
        context.UploadValue( view.mCullView, 0, cullView );
    }

    // ------------------------------------------------------------------------------------
    // GeometryModule: camera culling
    // ------------------------------------------------------------------------------------

    auto GeometryModule::RegisterViewLists( FrameGraph &graph, const uint2 &size ) -> void {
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
        view.mImpostors = CreateBuffer( graph, "GeometryImpostorCards", 65'536, rhi::BufferUsageFlagsBits::IndirectDraw );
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
            mHiZSize = size;
            view.mHiZ = graph.Create( FGTextureDescription{}
                .SetName( "GeometryHiZ" )
                .SetWidth( size.x )
                .SetHeight( size.y )
                .SetMipCount( GetHiZLevels( size ) )
                .SetFormat( rhi::Format::eR32_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        }
    }

    auto GeometryModule::RegisterClusterCulling( FrameGraph &graph, VirtualPhase phase ) -> void {
        auto &view{ graph.GetOrCreate<GeometryViewInfo>() };

        if ( !mVirtualGeometryEnabled || ( phase == VirtualPhase::eSecond && !view.mOcclusion ) ) {
            return;
        }

        if ( phase == VirtualPhase::eFirst ) {
            view.mClusters = &mClusterCulling;
            mClusterCulling.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
                views.push_back( BuildCullView( false ) );
            } );

            if ( view.mOcclusion ) {
                mClusterCulling.SetOcclusion( view.mHiZ, view.mHiZFrame, [this, pyramid = view.mHiZ]( TransferContext &context ) {
                    auto last{ mLastHiZ };
                    last.mEnabled = mOcclusionHistoryValid && !mCullingDebugCamera ? last.mEnabled : 0u;
                    last.mPyramid = context.GetSRV( pyramid );
                    return last;
                } );
            }

            mClusterCulling.Register( graph, VirtualCullingDescription{
                .mName = "Clusters",
                .mPassGroup = kPassGroup,
                .mHasOcclusion = view.mOcclusion,
                .mListsSmall = mComputeClustersEnabled,
            } );
        }

        mClusterCulling.RegisterPhase( graph, phase );

        if ( phase == VirtualPhase::eSecond || !view.mOcclusion ) {
            mClusterCulling.RegisterReadback( graph );
        }
    }

    auto GeometryModule::RegisterCameraCulling( FrameGraph &graph, rhi::RenderResolution resolution ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        const auto [width, height]{ rhi::InferDimensions( resolution ) };
        RegisterViewLists( graph, uint2{ width, height } );

        mResetPipeline = CreatePipeline( graph, "GeometryCullReset_Pipeline", "GeometryCullReset_Comp.slang" );
        mCullPipeline = CreatePipeline( graph, "GeometryCull_Pipeline", "GeometryCull_Comp.slang" );
        mFinalizePipeline = CreatePipeline( graph, "GeometryCullFinalize_Pipeline", "GeometryCullFinalize_Comp.slang" );

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto &view{ graph.GetData<GeometryViewInfo>() };
        mFirstPartitions.Create( graph, mOcclusionCullingEnabled ? "GeometryCullSeed" : "GeometryCull", kPassGroup );

        if ( mOcclusionCullingEnabled ) {
            mFinalPartitions.Create( graph, "GeometryCullFinal", kPassGroup );
        }

        // Stream storage, blend order and the cull view of this camera.
        {
            auto task{ FGTask::Transfer( "GeometryPrepareView", kPassGroup ) };
            task.CopyDestination( view.mCullView ).CopyDestination( view.mBlendOrder ).CopyDestination( view.mImpostors );
            mFirstPartitions.UsePrepare( task );

            if ( mOcclusionCullingEnabled ) {
                mFinalPartitions.UsePrepare( task );
            }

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
            auto task{ FGTask::Compute( "GeometryReset", kPassGroup ) };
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
        graph.AddTask( FGTask::Transfer( "GeometryCullStatistics_Copy", kPassGroup )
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
                .mTriangles = counts[as<usize>( GeometryCullStatistic::eTriangles )],
                .mFullTriangles = counts[as<usize>( GeometryCullStatistic::eFullTriangles )],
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

        auto &partitions{ finalCull ? mFinalPartitions : mFirstPartitions };
        partitions.Register( graph, PartitionCullingDescription{
            .mViews = view.mCullView,
            .mViewStride = sizeof( GeometryCullView ),
            .mPyramid = finalCull ? view.mHiZ : FGTextureHandle{},
            .mPyramidRecord = finalCull ? view.mHiZFrame : FGBufferHandle{},
            .mStatistics = counts ? view.mStatistics : FGBufferHandle{},
        } );

        auto task{ FGTask::Compute( name, kPassGroup ) };
        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );
        partitions.Use( task );
        task.Reads( scene.mCameraDrawBuffer )
            .Reads( view.mCullView )
            .ReadsWrites( list.mCommands )
            .ReadsWrites( view.mImpostors )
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

            task.Reads( view.mHiZ );
        }

        graph.AddTask( task.Executes( [this, stream, finalCull, counts]( ComputeContext &context, Blackboard &blackboard ) {
            const auto &info{ blackboard.Get<GeometrySceneInfo>() };
            const auto &view{ blackboard.Get<GeometryViewInfo>() };
            const auto &list{ view.mStreams[as<usize>( stream )] };
            const auto &recovery{ view.mStreams[as<usize>( GeometryStream::eRecovery )] };
            const auto &partitions{ finalCull ? mFinalPartitions : mFirstPartitions };

            if ( !info.mMeshesVisible ) {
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
                .mPartitions = partitions.GetList( context ),
                .mJobs = mUseMeshShaders ? address( list.mJobs ) : 0,
                .mJobCounts = mUseMeshShaders ? address( list.mCounts ) + 4 * sizeof( u32 ) : 0,
                .mRecoveryJobs = mUseMeshShaders && finalCull ? address( recovery.mJobs ) : 0,
                .mRecoveryJobCounts = mUseMeshShaders && finalCull ? address( recovery.mCounts ) + 4 * sizeof( u32 ) : 0,
                .mStatistics = counts ? address( view.mStatistics ) : 0,
                .mImpostors = mWorld->mImpostorPlacements.empty() || !mImpostorsEnabled ? 0 : address( view.mImpostors ),
                .mMode = mode,
                .mCommandStride = drawCount * 2,
                .mJobCapacity = view.mJobCapacity,
            } );
            partitions.Dispatch( context );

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

        auto task{ FGTask::Compute( names[as<usize>( stream )], kPassGroup ) };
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

    auto GeometryModule::RegisterHiZ( FrameGraph &graph ) -> void {
        const auto &view{ graph.GetData<GeometryViewInfo>() };
        mHiZPipeline = CreatePipeline( graph, "GeometryHiZBuild_Pipeline", "GeometryHiZBuild_Comp.slang" );

        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };
        const auto size{ mHiZSize };
        const auto levels{ GetHiZLevels( size ) };

        graph.AddTask( FGTask::Compute( "GeometryHiZ_Build", kPassGroup )
            .Reads( depth )
            .Writes( view.mHiZ )
            .Executes( [this, depth, pyramid = view.mHiZ, size, levels]( ComputeContext &context, Blackboard & ) {
                struct Parameters {
                    u32 mSource{};
                    u32 mTarget{};
                    uint2 mSourceSize{};
                    uint2 mTargetSize{};
                    u32 mCopy{};
                };

                context.Bind( mHiZPipeline );

                for ( u32 level{}; level < levels; ++level ) {
                    if ( level > 0 ) {
                        context.WaitForWrites( pyramid );
                    }

                    const auto levelSize{ glm::max( size >> level, 1u ) };

                    context.SetParameters( Parameters{
                        .mSource = level == 0 ? context.GetSRV( depth ) : context.GetUAV( pyramid, level - 1 ),
                        .mTarget = context.GetUAV( pyramid, level ),
                        .mSourceSize = level == 0 ? size : glm::max( size >> ( level - 1 ), 1u ),
                        .mTargetSize = levelSize,
                        .mCopy = level == 0 ? 1u : 0u,
                    } );
                    context.Dispatch( GetGroupCount( levelSize.x, kHiZBuildGroupSize ), GetGroupCount( levelSize.y, kHiZBuildGroupSize ), 1 );
                }
            } ) );

        auto task{ FGTask::Transfer( "GeometryHiZFrame_Upload", kPassGroup ) };
        task.CopyDestination( view.mHiZFrame );

        graph.AddTask( task.Executes( [this, size, levels]( TransferContext &context, Blackboard &blackboard ) {
            const auto &view{ blackboard.Get<GeometryViewInfo>() };
            const GeometryHiZFrame frame{
                .mViewProjection = mCamera ? mFilmShift * mCamera->GetViewProjection() : float4x4{ 1.0f },
                .mDimensions = size,
                .mLevelCount = levels,
                .mEnabled = mCamera && !mCullingDebugCamera ? 1u : 0u,
                .mPyramid = context.GetSRV( view.mHiZ ),
            };

            context.UploadValue( view.mHiZFrame, 0, frame );
            mLastHiZ = frame;
        } ) );
    }

    auto GeometryModule::RegisterOcclusionCulling( FrameGraph &graph ) -> void {
        if ( !mOcclusionCullingEnabled ) {
            return;
        }

        RegisterHiZ( graph );
        RegisterCull( graph, "GeometryCullFinal", GeometryStream::eFinal, true );
        RegisterFinalize( graph, GeometryStream::eFinal );
        RegisterFinalize( graph, GeometryStream::eRecovery );
        RegisterCullStatistics( graph );
    }
}// namespace mikoto::renderer
