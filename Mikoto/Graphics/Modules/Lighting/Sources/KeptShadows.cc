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

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/matrix_access.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Modules/Lighting/KeptShadows.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>

#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace core;

    // =================================================
    // Pages of a large shadow map
    // =================================================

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

    // Frames until a count has come back from the GPU Device for sure.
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
            return graph.CreateCompute( name, shader );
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
            .Executes( [this]( TransferContext &context ) {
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
            .Executes( [this]( ComputeContext &context ) {
                if ( !IsActive() ) {
                    return;
                }

                context.Bind( mResetPipeline );
                context.SetParameters( FrameParameters{ .mFrame = context.GetAddress( mInfo.mFrame ) } );
                context.DispatchThreads( kShadowPageLevels * kWindowPages, kThreads );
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
                context.DispatchThreads( resolution, kWantedGroupSide );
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
                        context.DispatchThreads( count, kThreads );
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
            .Executes( [this]( ComputeContext &context ) {
                if ( !IsActive() ) {
                    return;
                }

                context.Bind( mUpdatePipeline );
                context.SetParameters( FrameParameters{ .mFrame = context.GetAddress( mInfo.mFrame ) } );
                context.DispatchThreads( mPoolPages, kThreads );
                context.WaitForBufferWrites();

                context.Bind( mTakePipeline );
                context.SetParameters( FrameParameters{ .mFrame = context.GetAddress( mInfo.mFrame ) } );
                context.DispatchThreads( kShadowPageLevels * kWindowPages, kThreads );
            } ) );

        graph.AddTask( FGTask::Compute( "ShadowPages_Empty", kPassGroup )
            .Reads( mInfo.mFrame )
            .Reads( mInfo.mTable )
            .Reads( mLists )
            .Reads( mCounts )
            .ReadsWrites( mInfo.mPool )
            .ReadsWrites( mDrawn )
            .RunsWhen( isPlanned )
            .Executes( [this]( ComputeContext &context ) {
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
            .Executes( [this]( TransferContext &context ) {
                if ( !IsActive() ) {
                    return;
                }

                context.CopyBuffer( mCounts, mCountsReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &, const FGResources &manager ) {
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

    auto ShadowPages::ReadBack( const FGResources &manager ) -> void {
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

    // =================================================
    // The cascade that is kept
    // =================================================

    // The view follows the camera in steps of this many texels, so that a strip is drawn now and then instead of a line every frame.
    static constexpr i32 kStep{ 16 };

    // Around a changed caster, for the filter and for rounding.
    static constexpr f32 kChangeBorder{ 2.0f };

    // From this share of the map on, all of it is drawn again.
    static constexpr f32 kMostShare{ 0.6f };

    // The sun may turn this far before the map follows; the cosines of 0.05 and 1 degree.
    static constexpr f32 kSameDirection{ 0.99999962f };
    static constexpr f32 kNearDirection{ 0.99984770f };

    // Frames until a map is drawn again: finer clusters and textures may have streamed in. A near one doesn't wait as
    // long, but only when some clusters did.
    static constexpr u64 kOldestMap{ 300 };
    static constexpr u64 kOldestNearMap{ 30 };

    static auto Wrap( const i32 value, const i32 size ) -> i32 {
        const auto rest{ value % size };
        return rest < 0 ? rest + size : rest;
    }

    auto ShadowArea::IsEmpty() const -> bool {
        return mFirst.x >= mLast.x || mFirst.y >= mLast.y;
    }

    auto ShadowArea::GetSize() const -> u64 {
        return IsEmpty() ? 0 : static_cast<u64>( mLast.x - mFirst.x ) * static_cast<u64>( mLast.y - mFirst.y );
    }

    static auto Join( const ShadowArea &a, const ShadowArea &b ) -> ShadowArea {
        return { .mFirst = glm::min( a.mFirst, b.mFirst ), .mLast = glm::max( a.mLast, b.mLast ) };
    }

    auto KeptCascade::Reset() -> void {
        mIsReset = true;
    }

    auto KeptCascade::GetBorder() -> u32 {
        return kStep / 2 + 1;
    }

    auto KeptCascade::GetMatrix() const -> const float4x4 & {
        return mMatrix;
    }

    auto KeptCascade::GetAreas() const -> const eastl::fixed_vector<ShadowArea, kMostAreas, false> & {
        return mAreas;
    }

    auto KeptCascade::GetShift() const -> uint2 {
        const auto size{ static_cast<i32>( mFit.mSize ) };
        return { static_cast<u32>( Wrap( mOrigin.x, size ) ), static_cast<u32>( Wrap( mOrigin.y, size ) ) };
    }

    auto KeptCascade::GetAreaMatrix( const ShadowArea &area ) const -> float4x4 {
        // From -1 to 1 across the area, y upward.
        const auto size{ static_cast<f32>( mFit.mSize ) };
        const float2 extent{ area.mLast - area.mFirst };
        const float2 middle{ float2{ area.mFirst + area.mLast } * 0.5f };
        const float2 scale{ size / extent };
        const float2 place{ middle.x / size * 2.0f - 1.0f, 1.0f - middle.y / size * 2.0f };
        return glm::scale( float4x4{ 1.0f }, float3{ scale, 1.0f } ) * glm::translate( float4x4{ 1.0f }, float3{ -place, 0.0f } ) * mMatrix;
    }

    auto KeptCascade::GetPieces( const ShadowArea &area ) const -> Pieces {
        const auto size{ static_cast<i32>( mFit.mSize ) };
        const glm::ivec2 shift{ GetShift() };
        Pieces pieces{};

        // The part of the view that is past the texture's end starts over at its beginning.
        for ( const auto y: { shift.y, shift.y - size } ) {
            for ( const auto x: { shift.x, shift.x - size } ) {
                const glm::ivec2 place{ x, y };
                const ShadowPiece piece{
                    .mArea = {
                        .mFirst = glm::max( area.mFirst + place, glm::ivec2{ 0 } ),
                        .mLast = glm::min( area.mLast + place, glm::ivec2{ size } ),
                    },
                    .mShift = place,
                };

                if ( !piece.mArea.IsEmpty() ) {
                    pieces.push_back( piece );
                }
            }
        }

        return pieces;
    }

    auto KeptCascade::AddArea( ShadowArea area ) -> void {
        const auto size{ static_cast<i32>( mFit.mSize ) };
        area.mFirst = glm::clamp( area.mFirst, glm::ivec2{ 0 }, glm::ivec2{ size } );
        area.mLast = glm::clamp( area.mLast, glm::ivec2{ 0 }, glm::ivec2{ size } );

        if ( area.IsEmpty() ) {
            return;
        }

        if ( mAreas.size() < kMostAreas ) {
            mAreas.push_back( area );
            return;
        }

        // It joins the area that grows least by it.
        const auto getGrowth{ [&]( const ShadowArea &other ) { return Join( other, area ).GetSize() - other.GetSize(); } };
        const auto closest{ eastl::min_element( mAreas.begin(), mAreas.end(), [&]( const ShadowArea &a, const ShadowArea &b ) { return getGrowth( a ) < getGrowth( b ); } ) };
        *closest = Join( *closest, area );
    }

    auto KeptCascade::Update( const CascadeFit &fit, const GeometryWorld &geometry, const bool mayRefresh ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // Its rows are the light's axes: right, up, and against the light.
        const auto getForward{ []( const float4x4 &rotation ) { return -float3{ glm::row( rotation, 2 ) }; } };
        const f32 turn{ glm::dot( getForward( fit.mRotation ), getForward( mFit.mRotation ) ) };
        const bool isSameShape{ fit.mRadius == mFit.mRadius && fit.mPadding == mFit.mPadding && fit.mSize == mFit.mSize };
        const bool keepsDirection{ fit.mIsNear ? fit.mRotation == mFit.mRotation : turn >= kSameDirection || ( turn >= kNearDirection && !mayRefresh ) };
        const auto clusterRevision{ geometry.mClusters.GetRevision() };
        const bool isOld{ mAge > kOldestMap || ( fit.mIsNear && mAge > kOldestNearMap && clusterRevision != mClusterRevision ) };
        bool isWhole{ mIsReset || !isSameShape || !keepsDirection || ( isOld && mayRefresh ) };

        const auto rotation{ isWhole ? fit.mRotation : mFit.mRotation };
        mFit = fit;
        mFit.mRotation = rotation;

        const auto size{ static_cast<i32>( fit.mSize ) };
        const f32 texel{ 2.0f * fit.mRadius / static_cast<f32>( fit.mSize ) };
        const float3 center{ rotation * float4{ fit.mCenter, 1.0f } };

        // Steps across, and longer ones along the light, where the depth of everything changes.
        const auto step{ [&]( const f32 place ) { return static_cast<i32>( glm::round( place / ( texel * static_cast<f32>( kStep ) ) ) ) * kStep; } };
        const glm::ivec2 middle{ step( center.x ), step( center.y ) };
        const f32 depthCenter{ glm::round( -center.z / fit.mPadding ) * fit.mPadding };
        const f32 reach{ fit.mRadius + fit.mPadding * 1.5f };
        isWhole |= depthCenter != mDepthCenter;
        mDepthCenter = depthCenter;

        auto projection{ glm::orthoRH_ZO( -fit.mRadius, fit.mRadius, -fit.mRadius, fit.mRadius, depthCenter - reach, depthCenter + reach ) };
        projection[3].x = -2.0f * static_cast<f32>( middle.x ) / static_cast<f32>( size );
        projection[3].y = -2.0f * static_cast<f32>( middle.y ) / static_cast<f32>( size );
        mMatrix = projection * rotation;

        // Rows of the map go down while the light's axis goes up.
        const glm::ivec2 origin{ middle.x - size / 2, -middle.y - size / 2 };
        const auto moved{ origin - mOrigin };
        mOrigin = origin;

        // A frame without this view would have taken its changes along.
        isWhole |= mChangeFrame + 1 != geometry.mCasterChangeFrame || glm::any( glm::greaterThanEqual( glm::abs( moved ), glm::ivec2{ size } ) );
        mChangeFrame = geometry.mCasterChangeFrame;
        mIsReset = false;
        mAreas.clear();

        if ( !isWhole ) {
            // The strips that have come into view.
            AddArea( { .mFirst = { moved.x > 0 ? size - moved.x : 0, 0 }, .mLast = { moved.x > 0 ? size : -moved.x, size } } );
            AddArea( { .mFirst = { 0, moved.y > 0 ? size - moved.y : 0 }, .mLast = { size, moved.y > 0 ? size : -moved.y } } );

            const glm::mat3 axes{ rotation };
            const glm::mat3 sizes{ glm::abs( axes[0] ), glm::abs( axes[1] ), glm::abs( axes[2] ) };
            const auto &changes{ geometry.mCasterChanges };

            for ( usize change{}; change < changes.size(); change += 2 ) {
                if ( changes[change].w == 0.0f ) {
                    continue;
                }

                const float3 place{ axes * float3{ changes[change] } };
                const float3 extent{ sizes * float3{ changes[change + 1] } };
                const float2 middleTexel{ float2{ place.x, -place.y } / texel - float2{ origin } };
                const float2 reachTexels{ float2{ extent } / texel + kChangeBorder };

                // Far outside, numbers may not fit into a texel's.
                if ( glm::all( glm::lessThan( glm::abs( middleTexel - static_cast<f32>( size / 2 ) ), reachTexels + static_cast<f32>( size / 2 ) ) ) ) {
                    const float2 most{ static_cast<f32>( size ) };
                    AddArea( {
                        .mFirst = glm::ivec2{ glm::clamp( glm::floor( middleTexel - reachTexels ), float2{ 0.0f }, most ) },
                        .mLast = glm::ivec2{ glm::clamp( glm::ceil( middleTexel + reachTexels ), float2{ 0.0f }, most ) },
                    } );
                }
            }

            u64 area{};

            for ( const auto &part: mAreas ) {
                area += part.GetSize();
            }

            isWhole = static_cast<f32>( area ) > kMostShare * static_cast<f32>( size ) * static_cast<f32>( size );
        }

        ++mAge;

        if ( isWhole ) {
            mAge = 0;
            mClusterRevision = clusterRevision;
            mAreas.clear();
            mAreas.push_back( { .mFirst = { 0, 0 }, .mLast = { size, size } } );
        }
    }

    // =================================================
    // Shadows of lamps
    // =================================================

    static constexpr u32 kLargestTile{ 2048 };
    static constexpr u32 kSmallestTile{ 64 };

    // How shaders read a tile ( base/ShadowMap_Helpers.slang ).
    static constexpr u32 kTileStep{ 64 };
    static constexpr u32 kTilePlaceBits{ 10 };
    static constexpr u32 kMissingTile{ ~u32{} };

    // Texels around a face of the cube that only the filter reads.
    static constexpr f32 kFaceBorder{ 2.0f };

    // Texels per pixel that the lamp's reach takes on the screen. A face of the cube sees a quarter of the way around.
    static constexpr f32 kSpotTexelsPerPixel{ 1.0f };
    static constexpr f32 kFaceTexelsPerPixel{ 0.5f };

    // A map keeps its size while the wanted one stays between these shares of it, so that it doesn't change to and fro.
    static constexpr f32 kKeepAbove{ 0.4f };
    static constexpr f32 kKeepBelow{ 1.25f };

    static constexpr u32 kMostHalvings{ 4 };
    // Sizes go up again only once they would leave this much of the texture free.
    static constexpr f32 kRoomToGrow{ 0.8f };

    static constexpr f32 kFadeStep{ 1.0f / 15.0f };// a frame

    // Lamps out of sight keep their maps for this many frames, unless somebody else needs the room.
    static constexpr u64 kFramesToKeep{ 120 };

    // Even what never seems to change is drawn again now and then: clusters may have streamed in.
    static constexpr u64 kOldestLampMap{ 240 };

    // How often a lamp looks for things in its reach that never stand still.
    static constexpr u64 kRestlessInterval{ 64 };

    // The first lamps follow what moves every frame, the others every second one.
    static constexpr u32 kEveryFrameLamps{ 8 };

    // With more changes than this, everything counts as changed.
    static constexpr usize kMostChanges{ 4096 };

    // ------------------------------------------------------------------------------------
    // Tiles
    // ------------------------------------------------------------------------------------

    auto ShadowTileAtlas::GetLargestTile() -> u32 {
        return kLargestTile;
    }

    auto ShadowTileAtlas::GetSmallestTile() -> u32 {
        return kSmallestTile;
    }

    auto ShadowTileAtlas::GetLevel( const u32 size ) -> usize {
        usize level{};

        while ( ( kLargestTile >> level ) > size ) {
            ++level;
        }

        return level;
    }

    auto ShadowTileAtlas::Reset( const uint2 size ) -> void {
        for ( auto &places: mFree ) {
            places.clear();
        }

        for ( u32 y{}; y < size.y; y += kLargestTile ) {
            for ( u32 x{}; x < size.x; x += kLargestTile ) {
                mFree[0].push_back( { x, y } );
            }
        }
    }

    auto ShadowTileAtlas::Take( const u32 size ) -> ShadowTile {
        const auto wanted{ GetLevel( size ) };
        auto level{ wanted };

        while ( mFree[level].empty() ) {
            if ( level == 0 ) {
                return {};
            }

            --level;
        }

        const auto place{ mFree[level].back() };
        mFree[level].pop_back();

        // Halve it until it fits, and keep the other three quarters.
        while ( level < wanted ) {
            ++level;
            const auto half{ kLargestTile >> level };
            mFree[level].push_back( place + uint2{ half, 0 } );
            mFree[level].push_back( place + uint2{ 0, half } );
            mFree[level].push_back( place + uint2{ half, half } );
        }

        return { .mPlace = place, .mSize = size };
    }

    auto ShadowTileAtlas::Return( const ShadowTile &tile ) -> void {
        auto level{ GetLevel( tile.mSize ) };
        auto place{ tile.mPlace };

        // Four free quarters become one tile again.
        while ( level > 0 ) {
            const auto side{ kLargestTile >> level };
            const auto parent{ place / ( side * 2 ) * ( side * 2 ) };
            auto &places{ mFree[level] };
            const auto isSibling{ [&]( const uint2 other ) { return other / ( side * 2 ) * ( side * 2 ) == parent; } };

            if ( eastl::count_if( places.begin(), places.end(), isSibling ) < 3 ) {
                break;
            }

            places.erase( eastl::remove_if( places.begin(), places.end(), isSibling ), places.end() );
            place = parent;
            --level;
        }

        mFree[level].push_back( place );
    }

    // ------------------------------------------------------------------------------------
    // Views
    // ------------------------------------------------------------------------------------

    auto ShadowLamp::HasSamePose( const ShadowLamp &other ) const -> bool {
        return mType == other.mType && mPosition == other.mPosition && mDirection == other.mDirection && mRange == other.mRange &&
               mOuterCosine == other.mOuterCosine && mClearance == other.mClearance && mLeftOutObject == other.mLeftOutObject;
    }

    static auto GetFaceCount( const ShadowLamp &lamp ) -> u32 {
        return lamp.mType == LightType::eSpot ? 1u : kLampFaces;
    }

    static auto GetFaceMatrix( const ShadowLamp &lamp, const u32 face, const u32 size ) -> float4x4 {
        const f32 farPlane{ glm::max( lamp.mRange, 0.02f ) };
        const f32 nearPlane{ glm::clamp( lamp.mClearance, glm::max( 0.001f, farPlane * 0.001f ), farPlane * 0.5f ) };

        if ( lamp.mType == LightType::eSpot ) {
            const float3 up{ glm::abs( lamp.mDirection.y ) > 0.99f ? float3{ 0, 0, 1 } : float3{ 0, 1, 0 } };
            const f32 angle{ glm::acos( glm::clamp( lamp.mOuterCosine, 0.001f, 0.99999f ) ) };
            return glm::perspectiveRH_ZO( angle * 2.0f, 1.0f, nearPlane, farPlane ) * glm::lookAtRH( lamp.mPosition, lamp.mPosition + lamp.mDirection, up );
        }

        static constexpr eastl::array<float3, kLampFaces> kDirections{ { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } } };
        static constexpr eastl::array<float3, kLampFaces> kUps{ { { 0, -1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 }, { 0, -1, 0 } } };

        // Wider than a quarter turn by a border the filter can reach into, so it never needs the next face.
        const auto texels{ static_cast<f32>( size ) };
        const auto angle{ 2.0f * glm::atan( texels / ( texels - 2.0f * kFaceBorder ) ) };
        return glm::perspectiveRH_ZO( angle, 1.0f, nearPlane, farPlane ) * glm::lookAtRH( lamp.mPosition, lamp.mPosition + kDirections[face], kUps[face] );
    }

    // Whether what a face can light may be in the picture.
    static auto IsFaceSeen( const ShadowLamp &lamp, const float4x4 &face, const float4x4 &view ) -> bool {
        const auto toWorld{ glm::inverse( face ) };
        eastl::array<float3, 5> corners{ { lamp.mPosition } };

        for ( u32 corner{}; corner < 4; ++corner ) {
            const auto point{ toWorld * float4{ ( corner & 1 ) != 0 ? 1.0f : -1.0f, ( corner & 2 ) != 0 ? 1.0f : -1.0f, 1.0f, 1.0f } };
            corners[corner + 1] = float3{ point } / point.w;
        }

        const auto isBehind{ [&]( const float4 &plane ) {
            return eastl::all_of( corners.begin(), corners.end(), [&]( const float3 &corner ) {
                return glm::dot( float3{ plane }, corner ) + plane.w < 0.0f;
            } );
        } };

        if ( lamp.mIsOneSided && isBehind( float4{ lamp.mDirection, -glm::dot( lamp.mDirection, lamp.mPosition ) } ) ) {
            return false;
        }

        // The rows of the view's matrix are its planes; the far one hides nothing worth asking.
        const auto rows{ glm::transpose( view ) };
        const eastl::array<float4, 5> planes{ rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[2] };
        return eastl::none_of( planes.begin(), planes.end(), isBehind );
    }

    // ------------------------------------------------------------------------------------
    // A frame
    // ------------------------------------------------------------------------------------

    auto LampShadows::SetQuality( const ShadowMapQuality quality ) -> void {
        switch ( quality ) {
            case ShadowMapQuality::eLow:
                mAtlasSize = { 2048, 2048 };
                mLargestSpot = 512;
                mLargestFace = 256;
                break;
            case ShadowMapQuality::eHigh:
                mAtlasSize = { 8192, 4096 };
                mLargestSpot = 2048;
                mLargestFace = 1024;
                break;
            case ShadowMapQuality::eUltra:
                mAtlasSize = { 8192, 8192 };
                mLargestSpot = 2048;
                mLargestFace = 1024;
                break;
            default:
                mAtlasSize = { 4096, 4096 };
                mLargestSpot = 1024;
                mLargestFace = 512;
                break;
        }

        Reset();
    }

    auto LampShadows::Reset() -> void {
        mLamps.clear();
        mAtlas.Reset( mAtlasSize );
    }

    auto LampShadows::SetScene( const GeometryWorld *geometry, const HairWorld *hair ) -> void {
        if ( geometry != mGeometry ) {
            Reset();
        }

        mGeometry = geometry;
        mHair = hair;
    }

    auto LampShadows::GetMaps() const -> const eastl::vector<LampShadowMaps> & {
        return mMaps;
    }

    auto LampShadows::GetDraws() const -> const eastl::vector<LampShadowDraw> & {
        return mDraws;
    }

    auto LampShadows::GetAtlasSize() const -> uint2 {
        return mAtlasSize;
    }

    auto LampShadows::Update( const eastl::span<const ShadowLamp> lamps, const scene::Camera &camera ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        ++mFrame;
        MatchLamps( lamps );
        FindChanges();
        ShareRoom();
        AssignTiles();
        CollectDraws( camera );
        CollectMaps();
    }

    auto LampShadows::MatchLamps( const eastl::span<const ShadowLamp> lamps ) -> void {
        for ( auto &lamp: mLamps ) {
            lamp.mIsListed = false;
        }

        mOrder.clear();

        for ( const auto &source: lamps ) {
            auto found{ eastl::find_if( mLamps.begin(), mLamps.end(), [&]( const Lamp &lamp ) { return lamp.mSource.mObject == source.mObject; } ) };

            if ( found == mLamps.end() ) {
                mLamps.push_back( Lamp{ .mSource = source } );
                found = mLamps.end() - 1;
            }

            auto &lamp{ *found };

            if ( !lamp.mSource.HasSamePose( source ) ) {
                lamp.mDrawnFaces = 0;
                lamp.mHasRestless = true;
            }

            if ( lamp.mTileSize != 0 && lamp.mFaceCount != GetFaceCount( source ) ) {
                ReleaseTiles( lamp );
            }

            lamp.mSource = source;
            lamp.mIsListed = true;
            lamp.mListedAt = mFrame;
            mOrder.push_back( static_cast<u32>( found - mLamps.begin() ) );
        }
    }

    auto LampShadows::FindChanges() -> void {
        if ( !mGeometry ) {
            return;
        }

        // A frame without this view would have taken its changes along.
        const auto &changes{ mGeometry->mCasterChanges };
        const bool hasMissed{ mChangeFrame + 1 != mGeometry->mCasterChangeFrame || changes.size() > kMostChanges * 2 };
        mChangeFrame = mGeometry->mCasterChangeFrame;

        for ( usize index{}; index < mLamps.size(); ++index ) {
            auto &lamp{ mLamps[index] };

            if ( lamp.mTileSize == 0 ) {
                continue;
            }

            const auto &source{ lamp.mSource };
            const auto isReached{ [&]( const float3 &lowest, const float3 &highest ) {
                return glm::distance( glm::clamp( source.mPosition, lowest, highest ), source.mPosition ) < source.mRange;
            } };

            if ( ( mFrame + index ) % kRestlessInterval == 0 || ( lamp.mHasRestless && lamp.mDrawnFaces == 0 ) ) {
                lamp.mHasRestless = mGeometry->HasRestlessCaster( source.mPosition, source.mRange );
            }

            bool hasChanged{ hasMissed || lamp.mHasRestless || mFrame - lamp.mDrawnAt > kOldestLampMap + index };

            for ( usize change{}; change < changes.size() && !hasChanged; change += 2 ) {
                const float3 center{ changes[change] };
                const float3 extent{ changes[change + 1] };
                hasChanged = isReached( center - extent, center + extent );
            }

            if ( mHair && !hasChanged ) {
                const auto &grooms{ mHair->GetGrooms() };
                hasChanged = eastl::any_of( grooms.begin(), grooms.end(), [&]( const HairWorld::Groom &groom ) {
                    return groom.mMoving && isReached( groom.mMinimum, groom.mMaximum );
                } );
            }

            if ( hasChanged ) {
                lamp.mStaleFaces = ~0u;
            }
        }
    }

    auto LampShadows::GetWantedSize( const Lamp &lamp ) const -> u32 {
        const bool isSpot{ lamp.mSource.mType == LightType::eSpot };
        const auto texels{ lamp.mSource.mScreenShare * ( isSpot ? kSpotTexelsPerPixel : kFaceTexelsPerPixel ) };

        if ( const auto held{ static_cast<f32>( lamp.mWantedSize ) }; texels > held * kKeepAbove && texels < held * kKeepBelow ) {
            return lamp.mWantedSize;
        }

        const auto largest{ isSpot ? mLargestSpot : mLargestFace };
        auto size{ kSmallestTile };

        while ( size < largest && static_cast<f32>( size ) < texels ) {
            size *= 2;
        }

        return size;
    }

    // How large everybody's maps may be, and who has to go without.
    auto LampShadows::ShareRoom() -> void {
        for ( const auto index: mOrder ) {
            auto &lamp{ mLamps[index] };
            lamp.mWantedSize = GetWantedSize( lamp );
        }

        const auto getSize{ [&]( const Lamp &lamp, const u32 halvings ) { return glm::max( lamp.mWantedSize >> halvings, kSmallestTile ); } };
        const auto getArea{ [&]( const Lamp &lamp, const u32 halvings ) {
            const u64 side{ getSize( lamp, halvings ) };
            return side * side * GetFaceCount( lamp.mSource );
        } };

        const u64 room{ u64{ mAtlasSize.x } * mAtlasSize.y };
        const auto before{ mHalvings };

        for ( mHalvings = 0; mHalvings < kMostHalvings; ++mHalvings ) {
            u64 area{};

            for ( const auto index: mOrder ) {
                area += getArea( mLamps[index], mHalvings );
            }

            if ( static_cast<f32>( area ) <= static_cast<f32>( room ) * ( mHalvings < before ? kRoomToGrow : 1.0f ) ) {
                break;
            }
        }

        u64 used{};

        for ( const auto index: mOrder ) {
            auto &lamp{ mLamps[index] };
            const auto area{ getArea( lamp, mHalvings ) };
            lamp.mHasRoom = used + area <= room;
            used += lamp.mHasRoom ? area : 0;
            lamp.mWantedSize = glm::max( lamp.mWantedSize, kSmallestTile );
        }
    }

    auto LampShadows::ReleaseTiles( Lamp &lamp ) -> void {
        if ( lamp.mTileSize == 0 ) {
            return;
        }

        for ( u32 face{}; face < lamp.mFaceCount; ++face ) {
            mAtlas.Return( lamp.mTiles[face] );
        }

        lamp.mTileSize = 0;
        lamp.mDrawnFaces = 0;
    }

    auto LampShadows::TakeTiles( Lamp &lamp ) -> bool {
        const auto size{ glm::max( lamp.mWantedSize >> mHalvings, kSmallestTile ) };
        lamp.mFaceCount = GetFaceCount( lamp.mSource );

        for ( u32 face{}; face < lamp.mFaceCount; ++face ) {
            lamp.mTiles[face] = mAtlas.Take( size );

            if ( lamp.mTiles[face].mSize == 0 ) {
                for ( u32 taken{}; taken < face; ++taken ) {
                    mAtlas.Return( lamp.mTiles[taken] );
                }

                return false;
            }
        }

        lamp.mTileSize = size;
        lamp.mDrawnFaces = 0;
        lamp.mStaleFaces = 0;
        return true;
    }

    auto LampShadows::AssignTiles() -> void {
        // A lamp that has to go fades out first.
        for ( auto &lamp: mLamps ) {
            if ( !lamp.mIsListed ) {
                continue;
            }

            const auto size{ glm::max( lamp.mWantedSize >> mHalvings, kSmallestTile ) };

            if ( lamp.mHasRoom && lamp.mTileSize != 0 && lamp.mTileSize != size ) {
                ReleaseTiles( lamp );
            }

            if ( !lamp.mHasRoom ) {
                lamp.mStrength = lamp.mTileSize != 0 ? glm::max( lamp.mStrength - kFadeStep, 0.0f ) : 0.0f;

                if ( lamp.mStrength == 0.0f ) {
                    ReleaseTiles( lamp );
                }
            }
            else {
                lamp.mStrength = glm::min( lamp.mStrength + kFadeStep, 1.0f );
            }
        }

        // The largest first: then they always fit into an empty texture.
        auto order{ mOrder };
        eastl::stable_sort( order.begin(), order.end(), [&]( const u32 a, const u32 b ) { return mLamps[a].mWantedSize > mLamps[b].mWantedSize; } );

        const auto takeAll{ [&] {
            return eastl::all_of( order.begin(), order.end(), [&]( const u32 index ) {
                auto &lamp{ mLamps[index] };
                return !lamp.mHasRoom || lamp.mTileSize != 0 || TakeTiles( lamp );
            } );
        } };

        // Lamps out of sight give up theirs, then everything is laid out anew.
        if ( !takeAll() ) {
            for ( auto &lamp: mLamps ) {
                if ( !lamp.mIsListed ) {
                    ReleaseTiles( lamp );
                }
            }

            if ( !takeAll() ) {
                for ( auto &lamp: mLamps ) {
                    lamp.mTileSize = 0;
                    lamp.mDrawnFaces = 0;
                }

                mAtlas.Reset( mAtlasSize );
                ( void )takeAll();
            }
        }
    }

    auto LampShadows::CollectDraws( const scene::Camera &camera ) -> void {
        mDraws.clear();
        const auto view{ camera.GetViewProjection() };

        for ( u32 rank{}; rank < mOrder.size(); ++rank ) {
            auto &lamp{ mLamps[mOrder[rank]] };

            if ( lamp.mTileSize == 0 ) {
                continue;
            }

            const bool mayFollow{ rank < kEveryFrameLamps || ( mFrame + rank ) % 2 == 0 };

            for ( u32 face{}; face < lamp.mFaceCount; ++face ) {
                const auto bit{ 1u << face };
                const bool isDrawn{ ( lamp.mDrawnFaces & bit ) != 0 };

                if ( !isDrawn ) {
                    lamp.mViewProjection[face] = GetFaceMatrix( lamp.mSource, face, lamp.mTileSize );
                }

                const bool isDue{ !isDrawn || ( ( lamp.mStaleFaces & bit ) != 0 && mayFollow ) };

                if ( !isDue || mDraws.size() >= kMostLampFaces || !IsFaceSeen( lamp.mSource, lamp.mViewProjection[face], view ) ) {
                    continue;
                }

                lamp.mDrawnFaces |= bit;
                lamp.mStaleFaces &= ~bit;
                lamp.mDrawnAt = mFrame;
                mDraws.push_back( LampShadowDraw{
                    .mTile = lamp.mTiles[face],
                    .mRecord = lamp.mSource.mRecord,
                    .mFace = face,
                    .mLeftOutObject = lamp.mSource.mLeftOutObject,
                    .mViewProjection = lamp.mViewProjection[face],
                    .mPositionRange = float4{ lamp.mSource.mPosition, lamp.mSource.mRange },
                } );
            }
        }
    }

    auto LampShadows::CollectMaps() -> void {
        mMaps.clear();

        for ( const auto index: mOrder ) {
            const auto &lamp{ mLamps[index] };

            if ( lamp.mTileSize == 0 ) {
                continue;
            }

            LampShadowMaps maps{
                .mRecord = lamp.mSource.mRecord,
                .mFaceCount = lamp.mFaceCount,
                .mKeptFaces = lamp.mDrawnFaces,
                .mStrength = lamp.mStrength,
                .mViewProjection = lamp.mViewProjection,
                .mPositionRange = float4{ lamp.mSource.mPosition, lamp.mSource.mRange },
            };
            maps.mTiles.fill( kMissingTile );

            for ( u32 face{}; face < lamp.mFaceCount; ++face ) {
                if ( ( lamp.mDrawnFaces & ( 1u << face ) ) != 0 ) {
                    const auto place{ lamp.mTiles[face].mPlace / kTileStep };
                    maps.mTiles[face] = place.x | ( place.y << kTilePlaceBits ) | ( static_cast<u32>( glm::log2( static_cast<f32>( lamp.mTileSize ) ) + 0.5f ) << ( 2 * kTilePlaceBits ) );
                }
            }

            mMaps.push_back( maps );
        }

        for ( const auto &draw: mDraws ) {
            const auto found{ eastl::find_if( mMaps.begin(), mMaps.end(), [&]( const LampShadowMaps &maps ) { return maps.mRecord == draw.mRecord; } ) };
            found->mKeptFaces &= ~( 1u << draw.mFace );
        }

        // Last, since the order above names lamps by their place.
        eastl::erase_if( mLamps, [&]( Lamp &lamp ) {
            if ( lamp.mIsListed || mFrame - lamp.mListedAt < kFramesToKeep ) {
                return false;
            }

            ReleaseTiles( lamp );
            return true;
        } );
    }

}// namespace mikoto::graphics
