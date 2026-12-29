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


#include <EASTL/algorithm.h>

#include <glm/gtc/matrix_access.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowPages.hh>

#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace core;

    // As in base/ShadowPages.slang.
    static constexpr u32 kPageSide{ 128 };
    static constexpr u32 kPageBytes{ kPageSide * kPageSide * sizeof( u32 ) };
    static constexpr u32 kWindowSide{ 128 };
    static constexpr u32 kWindowPages{ kWindowSide * kWindowSide };
    static constexpr u32 kLevelSide{ kPageSide * kWindowSide };
    static constexpr u32 kLists{ 3 };
    static constexpr u32 kCounts{ 8 };
    static constexpr u32 kCountDrawn{ 3 };
    static constexpr u32 kCountWanted{ 4 };
    static constexpr u32 kMarkWords{ 685 };
    static constexpr u32 kResetBit{ 1u << 0 };
    static constexpr u32 kStaleBit{ 1u << 1 };
    static constexpr u32 kOrthographicBit{ 1u << 2 };

    // Frames until a count has come back from the graphics card for sure.
    static constexpr u32 kFirstCounts{ 4 };

    static constexpr u32 kThreads{ 64 };
    static constexpr u32 kWantedGroupSide{ 8 };
    static constexpr u32 kEmptyGroupsPerPage{ kPageSide * kPageSide / ( kThreads * kThreads ) };

    // Meters across the finest level, so that its texels are half a millimeter wide.
    static constexpr f32 kFinestSide{ 8.0f };

    // The depth range follows the camera in steps, since every page has to be drawn again after one.
    static constexpr f32 kDepthRange{ 16'384.0f };
    static constexpr f32 kDepthStep{ kDepthRange / 8.0f };

    // With more changes than this, everything is drawn again.
    static constexpr usize kMostBoxes{ 4096 };

    // Of a caster's levels of detail, in texels.
    static constexpr f32 kLodError{ 0.5f };

    // The shadows get coarser while more pages are wanted than there are, and finer again once this share would do.
    static constexpr f32 kShortageStep{ 0.25f };
    static constexpr f32 kShortageRecovery{ 0.02f };
    static constexpr f32 kMostShortageBias{ 4.0f };
    static constexpr f32 kEasyShare{ 0.6f };

    // Matches Parameters of the ShadowPages*_Comp shaders that take nothing else.
    struct FrameParameters {
        u64 mFrame{};
    };

    static auto GetGroups( const u32 count, const u32 size ) -> u32 {
        return ( count + size - 1 ) / size;
    }

    auto ShadowPages::SetScene( const scene::World *scene ) -> void {
        auto *world{ scene ? &scene->GetRenderState()->GetGeometry() : nullptr };
        mIsReset |= world != mWorld;
        mScene = scene;
        mWorld = world;
        mClusters.SetWorld( mWorld );
    }

    auto ShadowPages::SetQuality( const ShadowMapQuality quality ) -> void {
        switch ( quality ) {
            case ShadowMapQuality::eLow:
                mPoolPages = 1024;
                mRays = 4;
                mQualityBias = 1.0f;
                break;
            case ShadowMapQuality::eHigh:
                mPoolPages = 4096;
                mRays = 16;
                mQualityBias = -0.5f;
                break;
            case ShadowMapQuality::eUltra:
                mPoolPages = 6144;
                mRays = 16;
                mQualityBias = -1.0f;
                break;
            default:
                mPoolPages = 2048;
                mRays = 8;
                mQualityBias = 0.0f;
                break;
        }
    }

    auto ShadowPages::SetVirtualGeometryEnabled( const bool enabled, const bool withPlants ) -> void {
        mVirtualGeometryEnabled = enabled;
        mPlantClustersEnabled = withPlants;
    }

    auto ShadowPages::SetAveraged( const bool enabled ) -> void {
        mIsAveraged = enabled;
    }

    auto ShadowPages::Skip() -> void {
        mIsActive = false;
        mIsReset = true;
    }

    auto ShadowPages::IsPlanned() const -> bool {
        return HasShadowLight( mScene, LightType::eDirectional );
    }

    auto ShadowPages::IsActive() const -> bool {
        return mIsActive;
    }

    auto ShadowPages::GetStatistics() const -> const ShadowPagesStatistics & {
        return mStatistics;
    }

    auto ShadowPages::Prepare( const scene::Camera &camera, const float4x4 &lightView, const f32 sunRadius, const uint2 resolution,
        eastl::span<float4x4, kShadowPageLevels> matrices ) -> void {
        // Its rows are the light's axes: right, up, and against the light.
        const float3 right{ glm::row( lightView, 0 ) };
        const float3 down{ -glm::row( lightView, 1 ) };
        const float3 forward{ -glm::row( lightView, 2 ) };
        const float3 eye{ glm::inverse( camera.GetViewMatrix() )[3] };
        const auto &projection{ camera.GetProjection() };
        const bool isOrthographic{ projection[3][3] != 0.0f };

        const f32 start{ glm::floor( ( glm::dot( forward, eye ) - kDepthRange * 0.5f ) / kDepthStep ) * kDepthStep };
        const f32 finest{ kFinestSide / kLevelSide };
        const bool isSame{ forward == mDirection && start == mDepthStart };
        mDirection = forward;
        mDepthStart = start;

        mFrame.mRight = float4{ right, finest };
        mFrame.mDown = float4{ down, start };
        mFrame.mForward = float4{ forward, kDepthRange };
        mFrame.mEye = float4{ eye, 2.0f / ( glm::abs( projection[1][1] ) * static_cast<f32>( eastl::max( resolution.y, 1u ) ) ) };
        mFrame.mPoolPages = mPoolPages;
        mFrame.mBias = mQualityBias + mShortageBias;
        mFrame.mFlags = ( mIsReset || !mIsActive ? kResetBit | kStaleBit : 0u ) | ( isSame ? 0u : kStaleBit ) | ( isOrthographic ? kOrthographicBit : 0u );
        mFrame.mNoise = mIsAveraged ? mFrame.mFrame : 0u;
        mFrame.mRays = mRays;
        mFrame.mSunRadius = sunRadius;
        ++mFrame.mFrame;

        for ( u32 level{}; level < kShadowPageLevels; ++level ) {
            const f32 page{ finest * static_cast<f32>( kPageSide ) * static_cast<f32>( 1u << level ) };
            const glm::ivec2 origin{ glm::ivec2{ glm::floor( float2{ glm::dot( right, eye ), glm::dot( down, eye ) } / page ) } - static_cast<i32>( kWindowSide / 2 ) };
            mFrame.mOrigins[level] = glm::ivec4{ origin, 0, 0 };

            // x and y from -1 to 1 across the window, y upward, and depth from 0 to 1.
            const f32 scale{ 2.0f / ( page * static_cast<f32>( kWindowSide ) ) };
            const float2 corner{ float2{ origin } * page };
            float4x4 matrix{ 0.0f };
            matrix = glm::row( matrix, 0, float4{ right * scale, -corner.x * scale - 1.0f } );
            matrix = glm::row( matrix, 1, float4{ -down * scale, corner.y * scale + 1.0f } );
            matrix = glm::row( matrix, 2, float4{ forward / kDepthRange, -start / kDepthRange } );
            matrix = glm::row( matrix, 3, float4{ 0.0f, 0.0f, 0.0f, 1.0f } );
            mMatrices[level] = matrix;
            matrices[level] = matrix;
        }

        mIsActive = true;
        mIsReset = false;
    }

    // ------------------------------------------------------------------------------------
    // Registration
    // ------------------------------------------------------------------------------------

    auto ShadowPages::CreateResources( FrameGraph &graph ) -> void {
        const auto create{ [&]( const char *name, const usize bytes, const rhi::BufferUsageFlags extra = rhi::BufferUsageFlagsBits::None,
                               const rhi::HeapType heap = rhi::HeapType::eDeviceLocal ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( ( heap == rhi::HeapType::eDeviceLocal ? rhi::BufferUsageFlags{ rhi::BufferUsageFlagsBits::Structured } : rhi::BufferUsageFlags{} ) | extra )
                .SetHeapType( heap ) );
        } };
        const auto createCompute{ [&]( const char *name, const char *shader ) {
            return graph.Create( FGPipelineDescription{}
                .SetName( name )
                .SetPipelineType( rhi::PipelineType::eCompute )
                .PushShader( shader, FGStageType::eCompute ) );
        } };
        // No targets: the pixel shader writes the pages itself.
        const auto createCaster{ [&]( const char *name, const char *geometry, const FGStageType stage, const char *pixel ) {
            return graph.Create( FGPipelineDescription{}
                .SetName( name )
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetTopology( rhi::PrimitiveTopology::eTriangleList )
                .SetCullMode( rhi::CullMode::eNone )
                .SetDepthTest( false )
                .SetDepthWrite( false )
                .PushShader( geometry, stage )
                .PushShader( pixel, FGStageType::ePixel ) );
        } };

        constexpr usize kTableBytes{ usize{ kShadowPageLevels } * kWindowPages * sizeof( u32 ) };
        constexpr usize kMarkBytes{ usize{ kShadowPageLevels } * kMarkWords * sizeof( u32 ) };
        constexpr usize kRectangleBytes{ ( usize{ kShadowPageLevels } + 1 ) * sizeof( uint4 ) };

        mInfo.mFrame = create( "ShadowPages_Frame", sizeof( Frame ), rhi::BufferUsageFlagsBits::CopyDest );
        mInfo.mTable = create( "ShadowPages_Table", kTableBytes );
        mInfo.mPool = create( "ShadowPages_Pool", usize{ mPoolPages } * kPageBytes );
        mWanted = create( "ShadowPages_Wanted", kTableBytes );
        mOwners = create( "ShadowPages_Owners", usize{ mPoolPages } * sizeof( uint4 ) );
        mLists = create( "ShadowPages_Lists", usize{ kLists } * mPoolPages * sizeof( u32 ) );
        mCounts = create( "ShadowPages_Counts", kCounts * sizeof( u32 ), rhi::BufferUsageFlagsBits::CopySource );
        mStale = create( "ShadowPages_Stale", kMarkBytes );
        mDrawn = create( "ShadowPages_Drawn", kMarkBytes + kRectangleBytes );
        mBoxes = create( "ShadowPages_Boxes", kMostBoxes * 2 * sizeof( float4 ), rhi::BufferUsageFlagsBits::CopyDest );
        mCountsReadback = create( "ShadowPages_CountsReadback", kCounts * sizeof( u32 ), rhi::BufferUsageFlagsBits::CopyDest, rhi::HeapType::eReadback );

        mResetPipeline = createCompute( "ShadowPages_ResetPipeline", "ShadowPagesReset_Comp.slang" );
        mWantedPipeline = createCompute( "ShadowPages_WantedPipeline", "ShadowPagesWanted_Comp.slang" );
        mStalePipeline = createCompute( "ShadowPages_StalePipeline", "ShadowPagesStale_Comp.slang" );
        mUpdatePipeline = createCompute( "ShadowPages_UpdatePipeline", "ShadowPagesUpdate_Comp.slang" );
        mTakePipeline = createCompute( "ShadowPages_TakePipeline", "ShadowPagesTake_Comp.slang" );
        mMarksPipeline = createCompute( "ShadowPages_MarksPipeline", "ShadowPagesMarks_Comp.slang" );
        mEmptyPipeline = createCompute( "ShadowPages_EmptyPipeline", "ShadowPagesEmpty_Comp.slang" );

        // In the order of GeometryLightPath.
        mCasterPipelines = {
            createCaster( "ShadowPages_Static", "ShadowPagesStatic_Vert.slang", FGStageType::eVertex, "ShadowPagesOpaque_Frag.slang" ),
            createCaster( "ShadowPages_Cached", "ShadowPagesCached_Vert.slang", FGStageType::eVertex, "ShadowPagesOpaque_Frag.slang" ),
            createCaster( "ShadowPages_Coverage", "ShadowPagesCoverage_Vert.slang", FGStageType::eVertex, "ShadowPagesCoverage_Frag.slang" ),
        };

        if ( mVirtualGeometryEnabled ) {
            mClusterPipelines = {
                createCaster( "ShadowPages_Clusters", "ShadowPagesOpaque_Mesh.slang", FGStageType::eMesh, "ShadowPagesOpaque_Frag.slang" ),
                createCaster( "ShadowPages_CoverageClusters", "ShadowPagesCoverage_Mesh.slang", FGStageType::eMesh, "ShadowPagesCoverage_Frag.slang" ),
            };
        }
    }

    auto ShadowPages::Register( FrameGraph &graph, const FGBufferHandle records, const uint2 resolution ) -> void {
        mIsReset = true;
        mIsActive = false;
        mFrame = {};
        mStatistics = {};
        CreateResources( graph );
        graph.GetOrCreate<ShadowPagesInfo>() = mInfo;

        // After the pass that uploads the records, which prepares this one.
        graph.AddTask( FGTask::Transfer( "ShadowPages_Upload", kPassGroup )
            .CopySource( records )
            .CopyDestination( mInfo.mFrame )
            .CopyDestination( mBoxes )
            .Executes( [this]( TransferContext &context, Blackboard & ) {
                Upload( context );
            } ) );

        RegisterUpdate( graph, resolution );
        RegisterCulling( graph, records );
        RegisterDraw( graph, records );
    }

    auto ShadowPages::RegisterUpdate( FrameGraph &graph, const uint2 resolution ) -> void {
        // Asked before Prepare. Were it IsActive, the first frame's passes would stay out: nothing would clear the
        // tables, and whoever looks up a shadow would follow what the memory held before.
        const auto isPlanned{ [this] { return IsPlanned(); } };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto &camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };
        const auto distance{ graph.GetData<PrepassModuleInfo>().mGBufferDistanceTarget };

        graph.AddTask( FGTask::Compute( "ShadowPages_Reset", kPassGroup )
            .Reads( mInfo.mFrame )
            .Writes( mWanted )
            .Writes( mInfo.mTable )
            .Writes( mOwners )
            .Writes( mStale )
            .Writes( mCounts )
            .RunsWhen( isPlanned )
            .Executes( [this]( ComputeContext &context, Blackboard & ) {
                if ( !IsActive() ) {
                    return;
                }

                context.Bind( mResetPipeline );
                context.SetParameters( FrameParameters{ .mFrame = context.GetAddress( mInfo.mFrame ) } );
                context.Dispatch( GetGroups( kShadowPageLevels * kWindowPages, kThreads ), 1, 1 );
            } ) );

        graph.AddTask( FGTask::Compute( "ShadowPages_Wanted", kPassGroup )
            .Reads( mInfo.mFrame )
            .Reads( camera )
            .Reads( depth )
            .Reads( distance )
            .ReadsWrites( mWanted )
            .RunsWhen( isPlanned )
            .Executes( [this, depth, distance, resolution]( ComputeContext &context, Blackboard &blackboard ) {
                if ( !IsActive() ) {
                    return;
                }

                // Matches Parameters of ShadowPagesWanted_Comp.slang.
                struct Parameters {
                    u64 mFrame{};
                    u64 mCamera{};
                    u32 mDepth{};
                    u32 mMeshDistance{};
                };

                context.Bind( mWantedPipeline );
                context.SetParameters( Parameters{
                    .mFrame = context.GetAddress( mInfo.mFrame ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mDepth = context.GetSRV( depth ),
                    .mMeshDistance = context.GetSRV( distance ),
                } );
                context.Dispatch( GetGroups( resolution.x, kWantedGroupSide ), GetGroups( resolution.y, kWantedGroupSide ), 1 );
            } ) );

        auto stale{ FGTask::Compute( "ShadowPages_Stale", kPassGroup ) };
        UseGeometryScene( stale, scene, FGPipelineStage::eComputeShader );
        graph.AddTask( stale.Reads( mInfo.mFrame )
            .Reads( mBoxes )
            .ReadsWrites( mStale )
            .RunsWhen( isPlanned )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                if ( !IsActive() ) {
                    return;
                }

                // Matches Parameters of ShadowPagesStale_Comp.slang.
                struct Parameters {
                    u64 mFrame{};
                    u64 mBoxes{};
                    u64 mScene{};
                    u32 mCount{};
                    u32 mPadding{};
                };

                const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
                const auto mark{ [&]( const u64 boxes, const u32 count ) {
                    if ( count > 0 ) {
                        context.SetParameters( Parameters{
                            .mFrame = context.GetAddress( mInfo.mFrame ),
                            .mBoxes = boxes,
                            .mScene = context.GetAddress( scene.mSceneBuffer ),
                            .mCount = count,
                        } );
                        context.Dispatch( GetGroups( count, kThreads ), 1, 1 );
                    }
                } };

                context.Bind( mStalePipeline );
                mark( context.GetAddress( mBoxes ), mBoxCount );
                mark( 0, scene.mInstanceSlotCount );
            } ) );

        graph.AddTask( FGTask::Compute( "ShadowPages_Update", kPassGroup )
            .Reads( mInfo.mFrame )
            .Reads( mWanted )
            .Reads( mStale )
            .ReadsWrites( mInfo.mTable )
            .ReadsWrites( mOwners )
            .ReadsWrites( mLists )
            .ReadsWrites( mCounts )
            .RunsWhen( isPlanned )
            .Executes( [this]( ComputeContext &context, Blackboard & ) {
                if ( !IsActive() ) {
                    return;
                }

                context.Bind( mUpdatePipeline );
                context.SetParameters( FrameParameters{ .mFrame = context.GetAddress( mInfo.mFrame ) } );
                context.Dispatch( GetGroups( mPoolPages, kThreads ), 1, 1 );
                context.WaitForBufferWrites();

                context.Bind( mTakePipeline );
                context.SetParameters( FrameParameters{ .mFrame = context.GetAddress( mInfo.mFrame ) } );
                context.Dispatch( GetGroups( kShadowPageLevels * kWindowPages, kThreads ), 1, 1 );
            } ) );

        graph.AddTask( FGTask::Compute( "ShadowPages_Empty", kPassGroup )
            .Reads( mInfo.mFrame )
            .Reads( mInfo.mTable )
            .Reads( mLists )
            .Reads( mCounts )
            .ReadsWrites( mInfo.mPool )
            .ReadsWrites( mDrawn )
            .RunsWhen( isPlanned )
            .Executes( [this]( ComputeContext &context, Blackboard & ) {
                if ( !IsActive() ) {
                    return;
                }

                context.Bind( mMarksPipeline );
                context.SetParameters( FrameParameters{ .mFrame = context.GetAddress( mInfo.mFrame ) } );
                context.Dispatch( kShadowPageLevels, 1, 1 );

                context.Bind( mEmptyPipeline );
                context.SetParameters( FrameParameters{ .mFrame = context.GetAddress( mInfo.mFrame ) } );
                context.Dispatch( mPoolPages * kEmptyGroupsPerPage, 1, 1 );
            } ) );

        graph.AddTask( FGTask::Transfer( "ShadowPages_CopyCounts", kPassGroup )
            .CopySource( mCounts )
            .CopyDestination( mCountsReadback )
            .KeepAlive()
            .RunsWhen( isPlanned )
            .Executes( [this]( TransferContext &context, Blackboard & ) {
                if ( !IsActive() ) {
                    return;
                }

                context.CopyBuffer( mCounts, mCountsReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &, const FGResourceManager &manager ) {
            ReadBack( manager );
        }, true );
    }

    auto ShadowPages::RegisterCulling( FrameGraph &graph, const FGBufferHandle records ) -> void {
        const eastl::array<FGBufferHandle, 2> reads{ mInfo.mFrame, mDrawn };

        mCasters.SetCondition( [this] { return IsPlanned(); } );
        mCasters.SetReads( reads );
        mCasters.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
            BuildViews( views );
        } );
        mCasters.Register( graph, "ShadowPageCasters", kPassGroup, kShadowPageLevels, GeometryDrawSet::eLight, mInfo.mFrame );

        if ( mVirtualGeometryEnabled ) {
            mClusters.SetCondition( [this] { return IsPlanned(); } );
            mClusters.SetReads( reads );
            mClusters.SetViewSource( [this]( eastl::vector<GeometryCullView> &views ) {
                BuildViews( views );
            } );
            mClusters.Register( graph, VirtualCullingDescription{
                .mName = "ShadowPageClusters",
                .mPassGroup = kPassGroup,
                .mMaximumViews = kShadowPageLevels,
                .mIsLight = true,
                .mAfter = records,
            } );
            mClusters.RegisterPhase( graph, VirtualPhase::eFirst );
            mClusters.RegisterReadback( graph );
        }
    }

    auto ShadowPages::RegisterDraw( FrameGraph &graph, const FGBufferHandle records ) -> void {
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto draw{ FGTask::Raster( "ShadowPages_Draw", kPassGroup ) };
        UseGeometryScene( draw, scene, FGPipelineStage::eVertexShader );
        mCasters.Use( draw, FGPipelineStage::eVertexShader );

        draw.IndexBuffer( scene.mIndexBuffer )
            .Reads( FGPipelineStage::ePixelShader, scene.mMaterialBuffer )
            .Reads( FGPipelineStage::ePixelShader, mInfo.mFrame )
            .Reads( FGPipelineStage::ePixelShader, mInfo.mTable )
            .Writes( FGPipelineStage::ePixelShader, mInfo.mPool );

        const auto useInGeometry{ [&]( const FGPipelineStage stage ) {
            draw.Reads( stage, records ).Reads( stage, mInfo.mFrame ).Reads( stage, mDrawn );
        } };
        useInGeometry( FGPipelineStage::eVertexShader );

        if ( mVirtualGeometryEnabled ) {
            UseGeometryScene( draw, scene, FGPipelineStage::eMeshShader );
            useInGeometry( FGPipelineStage::eMeshShader );
            mClusters.Use( draw, FGPipelineStage::eMeshShader );
        }

        graph.AddTask( draw.RunsWhen( [this] { return IsPlanned(); } )
            .Executes( [this, records]( RasterContext &context, Blackboard &blackboard ) {
                if ( !IsActive() ) {
                    return;
                }

                Draw( context, blackboard.Get<GeometrySceneInfo>(), records );
            } ) );
    }

    // ------------------------------------------------------------------------------------
    // A frame
    // ------------------------------------------------------------------------------------

    auto ShadowPages::Upload( TransferContext &context ) -> void {
        mBoxCount = 0;

        if ( !IsActive() ) {
            return;
        }

        // A frame without this view would have taken its changes along.
        const auto &changes{ mWorld->mCasterChanges };
        const bool hasMissed{ mChangeFrame + 1 != mWorld->mCasterChangeFrame };
        mChangeFrame = mWorld->mCasterChangeFrame;

        if ( hasMissed || changes.size() > kMostBoxes * 2 ) {
            mFrame.mFlags |= kStaleBit;
        }
        else if ( !changes.empty() ) {
            mBoxCount = static_cast<u32>( changes.size() / 2 );
            context.UploadArray( mBoxes, 0, changes );
        }

        mFrame.mTable = context.GetAddress( mInfo.mTable );
        mFrame.mPool = context.GetAddress( mInfo.mPool );
        mFrame.mWanted = context.GetAddress( mWanted );
        mFrame.mOwners = context.GetAddress( mOwners );
        mFrame.mLists = context.GetAddress( mLists );
        mFrame.mCounts = context.GetAddress( mCounts );
        mFrame.mStale = context.GetAddress( mStale );
        mFrame.mDrawn = context.GetAddress( mDrawn );
        mFrameAddress = context.GetAddress( mInfo.mFrame );
        context.UploadValue( mInfo.mFrame, 0, mFrame );
    }

    auto ShadowPages::BuildViews( eastl::vector<GeometryCullView> &views ) const -> void {
        if ( !IsActive() ) {
            return;
        }

        for ( u32 level{}; level < kShadowPageLevels; ++level ) {
            auto view{ MakeGeometryCullView( mMatrices[level],
                kGeometryCullLodBit | ( mVirtualGeometryEnabled ? kGeometryCullVirtualBit : 0u ) |
                    ( mPlantClustersEnabled ? kGeometryCullPlantsBit : 0u ) | ( level << kGeometryCullLevelShift ) ) };
            view.mWidth = kLevelSide;
            view.mHeight = kLevelSide;
            view.mLodError = kLodError;
            view.mShadowPages = mFrameAddress;
            views.push_back( view );
        }
    }

    auto ShadowPages::Draw( RasterContext &context, const GeometrySceneInfo &scene, const FGBufferHandle records ) const -> void {
        MKT_BEGIN_PROFILER();

        ShadowDrawParameters parameters{
            .mRecords = context.GetAddress( records ),
            .mMaterials = context.GetAddress( scene.mMaterialBuffer ),
            .mSampler = context.GetSampler( scene.mMaterialSampler ),
            .mPages = mFrameAddress,
        };

        // One picture for all levels; nothing is attached to it.
        constexpr auto kSide{ static_cast<f32>( kLevelSide ) };
        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ 0, static_cast<i32>( kLevelSide ), 0, static_cast<i32>( kLevelSide ) } ) );
        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( 0, kSide, 0, kSide, 0, 1 ) ) );

        for ( u32 level{}; level < kShadowPageLevels; ++level ) {
            // The levels' matrices stand behind those of the lights.
            parameters.mRecord = kMaxShadowRecords + level / kShadowRecordFaces;
            parameters.mFace = level % kShadowRecordFaces;
            parameters.mLevel = level;
            DrawShadowCasters( context, scene, mCasters, level, mCasterPipelines, parameters );

            if ( mVirtualGeometryEnabled && mClusters.IsActive() ) {
                DrawShadowClusters( context, mClusters, level, mClusterPipelines, parameters );
            }
        }

        context.EndRender();
    }

    auto ShadowPages::ReadBack( const FGResourceManager &manager ) -> void {
        const auto *counts{ static_cast<const u32 *>( manager.GetBufferMappedAddress( mCountsReadback ) ) };

        // The first time nothing has been copied yet.
        if ( !counts || !IsActive() || mFrame.mFrame < kFirstCounts ) {
            return;
        }

        mStatistics = ShadowPagesStatistics{ .mCapacity = mPoolPages, .mWanted = counts[kCountWanted], .mDrawn = eastl::min( counts[kCountDrawn], mPoolPages ) };

        if ( mStatistics.mWanted > mPoolPages ) {
            mShortageBias = glm::min( mShortageBias + kShortageStep, kMostShortageBias );
        }
        else if ( static_cast<f32>( mStatistics.mWanted ) < kEasyShare * static_cast<f32>( mPoolPages ) ) {
            mShortageBias = glm::max( mShortageBias - kShortageRecovery, 0.0f );
        }
    }
}// namespace mikoto::renderer
