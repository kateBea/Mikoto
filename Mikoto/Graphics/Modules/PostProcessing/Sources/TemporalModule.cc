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

#include <Core/TimeService.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/DepthOfFieldModule.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>
#include <Graphics/Modules/PostProcessing/TonemapModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Scene/Camera.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;

    // =================================================
    // Temporal anti-aliasing
    // =================================================

    // Matches kImageGroupWidth and kImageGroupHeight in base/ShaderConstants.slang.
    static constexpr u32 kImageGroupSide{ 8 };

    // Places on the film before they repeat. The finest quality keeps four pixels for one, and
    // needs a sample near each.
    static constexpr u32 kFilmPlaces{ 8 };
    static constexpr u32 kUltraFilmPlaces{ 32 };
    static constexpr u32 kUltraHistoryScale{ 2 };

    // Mirrors TemporalFrame in base/Temporal_Helpers.slang.
    struct TemporalFrame {
        float4x4 mPreviousTurnedViewProjection{ 1.0f };
        float4 mCameraStep{};

        float2 mFilmShift{};
        f32 mExposure{ 1.0f };
        f32 mSharpness{};

        uint2 mSize{};
        uint2 mHistorySize{};
        u32 mHasHistory{};
        u32 mHasOpaqueColor{};

        u64 mScene{};
        u64 mPreviousTransforms{};
        u32 mWindCount{};
        u32 mPadding{};
    };

    static_assert( sizeof( TemporalFrame ) == 144 );

    // Halton's low-discrepancy sequence, in ( 0, 1 ).
    static auto GetHalton( u32 index, u32 base ) -> f32 {
        f32 value{};
        f32 weight{ 1.0f };

        while ( index != 0 ) {
            weight /= as<f32>( base );
            value += weight * as<f32>( index % base );
            index /= base;
        }

        return value;
    }

    static auto CreateLinearSampler( FrameGraph &graph ) -> FGSamplerHandle {
        return graph.Create( FGSamplerDescription{}
            .SetName( "Temporal_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
    }

    static auto GetImageDescription( cstr name, uint2 size, rhi::Format format ) -> FGTextureDescription {
        return FGTextureDescription{}
            .SetName( name )
            .SetWidth( size.x )
            .SetHeight( size.y )
            .SetFormat( format )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess );
    }

    TemporalModule::TemporalModule( const rhi::RenderResolution resolution, const TemporalQuality quality, const bool usesNetwork )
        : mSize{ rhi::GetRenderDimensions( resolution ) },
          mQuality{ quality },
          mUsesNetwork{ usesNetwork } {
    }

    // Views of a buffer as a pass left it: with a moving film they would tremble.
    static auto ShowsRawBuffer( const FinalImageType type ) -> bool {
        switch ( type ) {
            case FinalImageType::eGBuffer_Color:
            case FinalImageType::eGBuffer_Emissive:
            case FinalImageType::eGBuffer_Normals:
            case FinalImageType::eGBuffer_Position:
            case FinalImageType::eWireframe:
            case FinalImageType::eDepthPrepass:
            case FinalImageType::eSsao:
            case FinalImageType::eRayTracedAmbientOcclusion:
            case FinalImageType::eDenoiserValidation:
            case FinalImageType::eOverdraw:
            case FinalImageType::eMeshlets:
            case FinalImageType::eMeshletsIndexed:
            case FinalImageType::eLevelsOfDetail:
            case FinalImageType::eVisibilityBuffer:
            case FinalImageType::eMotion:
            case FinalImageType::eTextureStreaming:
            case FinalImageType::eAmbientLight:
            case FinalImageType::eRadianceCache:
            case FinalImageType::eRadianceCacheState:
            case FinalImageType::eVirtualClusters:
            case FinalImageType::eVirtualGroups:
            case FinalImageType::eVirtualLevels:
            case FinalImageType::eTriangleSize:
            case FinalImageType::eShadowPages:
            case FinalImageType::eShadowTexels:
            case FinalImageType::eShadowKept:
            case FinalImageType::eShadowTiles:
            case FinalImageType::eShadingRate:
                return true;
            default:
                return false;
        }
    }

    auto TemporalModule::Prepare( const ViewFrame &frame ) -> void {
        const auto *scene{ frame.mWorld };
        const auto *camera{ frame.mCamera };
        const bool moves{ frame.mKey.mTemporal && !ShowsRawBuffer( frame.mSettings.mView.mFinalImage ) };

        mExposure = frame.mExposure;
        mSharpness = frame.mSettings.mTemporalAntiAliasing.mSharpness;

        // A cut also makes the exposure start over; the picture must not come out of the old one.
        const auto cutRevision{ camera ? camera->GetExposureRevision() : 0 };

        if ( scene != mScene || camera != mCamera || cutRevision != mCutRevision ) {
            ResetHistory();
        }

        mScene = scene;
        mCamera = camera;
        mCutRevision = cutRevision;
        mFilmShift = {};

        if ( camera && moves ) {
            const u32 places{ mQuality == TemporalQuality::eUltra ? kUltraFilmPlaces : kFilmPlaces };
            const u32 place{ mFrameIndex++ % places + 1 };
            mFilmShift = { GetHalton( place, 2 ) - 0.5f, GetHalton( place, 3 ) - 0.5f };
        }
    }

    auto TemporalModule::ResetHistory() -> void {
        mHasHistory = false;
        mHasNetworkHistory = false;
    }

    auto TemporalModule::RegisterOpaqueCopy( FrameGraph &graph ) -> void {
        if ( mUsesNetwork ) {
            return;
        }

        auto &info{ graph.GetOrCreate<TemporalModuleInfo>() };
        info.mOpaqueColor = graph.CreateTransient( GetImageDescription( "Temporal_OpaqueColor", mSize, graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );

        graph.AddTask( FGTask::Transfer( "Temporal_OpaqueCopy", kPassGroup )
            .CopySource( graph.GetData<GeomShadingModuleInfo>().mColorImage )
            .CopyDestination( info.mOpaqueColor )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                const rhi::TextureSlice slice{
                    .mWidth = mSize.x,
                    .mHeight = mSize.y,
                    .mDepth = 1,
                };

                context.CopyTexture( blackboard.Get<GeomShadingModuleInfo>().mColorImage, slice,
                    blackboard.Get<TemporalModuleInfo>().mOpaqueColor, slice );
            } ) );
    }

    auto TemporalModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mUsesNetwork ) {
            RegisterNetworkInputs( graph );
            RegisterNetwork( graph );
            RegisterNetworkOutput( graph );
            return;
        }

        RegisterResolve( graph );
        RegisterOutput( graph );
    }

    auto TemporalModule::RegisterFrameUpload( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TemporalModuleInfo>() };
        info.mFrame = graph.Create( FGBufferDescription{}
            .SetName( "Temporal_Frame" )
            .SetSizeBytes( sizeof( TemporalFrame ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        graph.AddTask( FGTask::Transfer( "Temporal_Upload", kPassGroup )
            .CopyDestination( info.mFrame )
            .CopySource( scene.mSceneBuffer )
            .CopySource( scene.mPreviousTransformBuffer )
            .RunsWhen( [this] { return mCamera != nullptr; } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<TemporalModuleInfo>() };
                const auto &scene{ blackboard.Get<GeometrySceneInfo>() };

                // Turned, not moved: the points it takes are relative to the camera.
                const auto turnedViewProjection{ mCamera->GetProjection() * float4x4{ float3x3{ mCamera->GetViewMatrix() } } };
                const float3 position{ mCamera->GetPosition() };

                context.UploadValue( info.mFrame, 0, TemporalFrame{
                    .mPreviousTurnedViewProjection = mHasHistory ? mPreviousTurnedViewProjection : turnedViewProjection,
                    .mCameraStep = float4{ mHasHistory ? position - mPreviousPosition : float3{ 0.0f }, 0.0f },
                    .mFilmShift = mFilmShift,
                    .mExposure = mExposure,
                    .mSharpness = mQuality == TemporalQuality::eMedium ? 0.0f : mSharpness,
                    .mSize = mSize,
                    .mHistorySize = GetHistorySize(),
                    .mHasHistory = mHasHistory ? 1u : 0u,
                    .mHasOpaqueColor = 1u,
                    .mScene = context.GetAddress( scene.mSceneBuffer ),
                    .mPreviousTransforms = context.GetAddress( scene.mPreviousTransformBuffer ),
                    .mWindCount = scene.mWindCount,
                } );

                mPreviousTurnedViewProjection = turnedViewProjection;
                mPreviousPosition = position;
                mHasHistory = true;
            } ) );
    }

    auto TemporalModule::RegisterMotionPasses( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TemporalModuleInfo>() };
        info.mMotion = graph.Create( GetImageDescription( "Temporal_Motion", mSize, rhi::Format::eRGBA16_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess | rhi::TextureUsageFlagsBits::RenderTarget ) );
        info.mDistance = graph.Create( GetImageDescription( "Temporal_Distance", mSize, rhi::Format::eR32_FLOAT ) );
        info.mPreviousDistance = graph.Create( GetImageDescription( "Temporal_PreviousDistance", mSize, rhi::Format::eR32_FLOAT ) );

        const auto pipeline{ graph.CreateCompute( "Temporal_MotionPipeline", "TemporalMotion_Comp.slang" ) };
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        auto task{ FGTask::Compute( "Temporal_Motion", kPassGroup ) };
        task.Reads( info.mFrame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( prepass.mPrepassDepthTarget )
            .Reads( prepass.mGBufferDistanceTarget )
            .Reads( scene.mIndexBuffer )
            .Reads( scene.mPreviousTransformBuffer )
            .Writes( info.mMotion )
            .Writes( info.mDistance );

        if ( prepass.mVisibilityBufferEnabled ) {
            task.Reads( prepass.mVisibilityTarget );
        }

        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );

        graph.AddTask( task
            .RunsWhen( [this] { return mCamera != nullptr; } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<TemporalModuleInfo>() };
                const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };

                // Matches MotionParameters in TemporalMotion_Comp.slang.
                struct Parameters {
                    u64 mFrame{};
                    u64 mCamera{};
                    u32 mDepth{};
                    u32 mMeshDistance{};
                    u32 mVisibility{};
                    u32 mHasVisibility{};
                    u32 mMotion{};
                    u32 mDistance{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mFrame = context.GetAddress( info.mFrame ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mDepth = context.GetSRV( prepass.mPrepassDepthTarget ),
                    .mMeshDistance = context.GetSRV( prepass.mGBufferDistanceTarget ),
                    .mVisibility = prepass.mVisibilityBufferEnabled ? context.GetSRV( prepass.mVisibilityTarget ) : 0u,
                    .mHasVisibility = prepass.mVisibilityBufferEnabled ? 1u : 0u,
                    .mMotion = context.GetUAV( info.mMotion ),
                    .mDistance = context.GetUAV( info.mDistance ),
                } );
                context.DispatchThreads( mSize, kImageGroupSide );
            } ) );
    }

    auto TemporalModule::RegisterResolve( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TemporalModuleInfo>() };
        info.mResolved = graph.Create( GetImageDescription( "Temporal_Resolved", GetHistorySize(), graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat ) );
        info.mHistory = graph.Create( GetImageDescription( "Temporal_History", GetHistorySize(), graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat ) );

        const auto pipeline{ graph.CreateCompute( "Temporal_ResolvePipeline", "TemporalResolve_Comp.slang" ) };
        const auto sampler{ CreateLinearSampler( graph ) };

        graph.AddTask( FGTask::Compute( "Temporal_Resolve", kPassGroup )
            .Reads( info.mFrame )
            .Reads( graph.GetData<GeomShadingModuleInfo>().mColorImage )
            .Reads( info.mOpaqueColor )
            .Reads( info.mMotion )
            .Reads( info.mDistance )
            .Reads( info.mPreviousDistance )
            .Reads( info.mHistory )
            .Writes( info.mResolved )
            .RunsWhen( [this] { return mCamera != nullptr; } )
            .Executes( [this, pipeline, sampler]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<TemporalModuleInfo>() };

                // Matches ResolveParameters in TemporalResolve_Comp.slang.
                struct Parameters {
                    u64 mFrame{};
                    u32 mColor{};
                    u32 mOpaqueColor{};
                    u32 mMotion{};
                    u32 mDistance{};
                    u32 mPreviousDistance{};
                    u32 mHistory{};
                    u32 mOutput{};
                    u32 mSampler{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mFrame = context.GetAddress( info.mFrame ),
                    .mColor = context.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mColorImage ),
                    .mOpaqueColor = context.GetSRV( info.mOpaqueColor ),
                    .mMotion = context.GetSRV( info.mMotion ),
                    .mDistance = context.GetSRV( info.mDistance ),
                    .mPreviousDistance = context.GetSRV( info.mPreviousDistance ),
                    .mHistory = context.GetSRV( info.mHistory ),
                    .mOutput = context.GetUAV( info.mResolved ),
                    .mSampler = context.GetSampler( sampler ),
                } );
                context.DispatchThreads( GetHistorySize(), kImageGroupSide );
            } ) );

        // The next frame's past, by exchanging storage.
        graph.SwapTexturesAfterPass( "Temporal_Resolve", info.mDistance, info.mPreviousDistance );
    }

    auto TemporalModule::RegisterOutput( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<TemporalModuleInfo>() };
        const auto pipeline{ graph.CreateCompute( "Temporal_OutputPipeline", "TemporalOutput_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Temporal_Output", kPassGroup )
            .Reads( info.mFrame )
            .Reads( info.mResolved )
            .Writes( graph.GetData<GeomShadingModuleInfo>().mColorImage )
            .RunsWhen( [this] { return mCamera != nullptr; } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<TemporalModuleInfo>() };

                // Matches OutputParameters in TemporalOutput_Comp.slang.
                struct Parameters {
                    u64 mFrame{};
                    u32 mHistory{};
                    u32 mColor{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mFrame = context.GetAddress( info.mFrame ),
                    .mHistory = context.GetSRV( info.mResolved ),
                    .mColor = context.GetUAV( blackboard.Get<GeomShadingModuleInfo>().mColorImage ),
                } );
                context.DispatchThreads( mSize, kImageGroupSide );
            } ) );

        graph.SwapTexturesAfterPass( "Temporal_Output", info.mResolved, info.mHistory );
    }

    auto TemporalModule::RegisterNetworkInputs( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TemporalModuleInfo>() };
        info.mNetworkDepth = graph.CreateTransient( GetImageDescription( "Dlaa_Depth", mSize, rhi::Format::eR32_FLOAT ) );
        info.mNetworkMotion = graph.CreateTransient( GetImageDescription( "Dlaa_Motion", mSize, rhi::Format::eRG16_FLOAT ) );
        info.mNetworkExposure = graph.CreateTransient( GetImageDescription( "Dlaa_Exposure", uint2{ 1u }, rhi::Format::eR32_FLOAT ) );

        const auto pipeline{ graph.CreateCompute( "Dlaa_InputPipeline", "DlaaInputs_Comp.slang" ) };
        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };

        graph.AddTask( FGTask::Compute( "Dlaa_Inputs", kPassGroup )
            .Reads( info.mFrame )
            .Reads( info.mMotion )
            .Reads( depth )
            .Writes( info.mNetworkDepth )
            .Writes( info.mNetworkMotion )
            .Writes( info.mNetworkExposure )
            .RunsWhen( [this] { return mCamera != nullptr; } )
            .Executes( [this, pipeline, depth]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<TemporalModuleInfo>() };

                // Matches DlaaInputParameters in DlaaInputs_Comp.slang.
                struct Parameters {
                    u64 mFrame{};
                    u32 mDepth{};
                    u32 mMotion{};
                    u32 mOutputDepth{};
                    u32 mOutputMotion{};
                    u32 mOutputExposure{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mFrame = context.GetAddress( info.mFrame ),
                    .mDepth = context.GetSRV( depth ),
                    .mMotion = context.GetSRV( info.mMotion ),
                    .mOutputDepth = context.GetUAV( info.mNetworkDepth ),
                    .mOutputMotion = context.GetUAV( info.mNetworkMotion ),
                    .mOutputExposure = context.GetUAV( info.mNetworkExposure ),
                } );
                context.DispatchThreads( mSize, kImageGroupSide );
            } ) );
    }

    auto TemporalModule::RegisterNetwork( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TemporalModuleInfo>() };
        info.mNetworkColor = graph.Create( GetImageDescription( "Dlaa_Color", mSize, graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess | rhi::TextureUsageFlagsBits::CopySource ) );

        mNetwork = graph.Create( FGDenoiserDescription{}
            .SetName( "Dlaa_Network" )
            .SetType( rhi::ImageDenoiserType::eDlssAntiAliasing )
            .SetInputSize( mSize )
            .SetOutputSize( mSize ) );

        // Starting writes the network's weights, every evaluation its history: the graph orders them.
        graph.AddTask( FGTask::Compute( "Dlaa_Initialize", kPassGroup )
            .Uses( FGPipelineStage::eCopy, mNetwork, FGResourceAccess::eWrite )
            .Uses( FGPipelineStage::eComputeShader, mNetwork, FGResourceAccess::eWrite )
            .RunsOnce()
            .Executes( [this]( ComputeContext &context ) {
                mIsNetworkReady = context.InitializeDenoiser( mNetwork );
                mHasNetworkHistory = false;
                mNetworkError = mIsNetworkReady ? eastl::string{} : context.GetDenoiserError( mNetwork );
            } ) );

        const auto color{ graph.GetData<GeomShadingModuleInfo>().mColorImage };

        graph.AddTask( FGTask::Compute( "Dlaa_Evaluate", kPassGroup )
            .Uses( FGPipelineStage::eComputeShader, mNetwork, FGResourceAccess::eWrite )
            .ReadsStorage( color )
            .ReadsStorage( info.mNetworkDepth )
            .ReadsStorage( info.mNetworkMotion )
            .ReadsStorage( info.mNetworkExposure )
            .Writes( info.mNetworkColor )
            .RunsWhen( [this] { return mCamera != nullptr; } )
            .Executes( [this, color]( ComputeContext &context, Blackboard &blackboard ) {
                EvaluateNetwork( context, color, blackboard.Get<TemporalModuleInfo>() );
            } ) );
    }

    auto TemporalModule::EvaluateNetwork( ComputeContext &context, const FGTextureHandle color, const TemporalModuleInfo &info ) -> void {
        mHasNetworkColor = false;

        if ( !mIsNetworkReady ) {
            return;
        }

        const auto result{ context.DispatchDenoiser( mNetwork, FGDenoiserDispatch{
            .mColor = color,
            .mDepth = info.mNetworkDepth,
            .mMotion = info.mNetworkMotion,
            .mExposure = info.mNetworkExposure,
            .mOutput = info.mNetworkColor,
            .mFrame = {
                // The picture moved by the shift, so a pixel shows what lies as far the other way.
                .mJitter = -mFilmShift,
                .mFrameTimeMilliseconds = as<f32>( TimeService::Get()->GetTimeStep( TimeUnit::eMilliseconds ) ),
                .mReset = !mHasNetworkHistory,
            },
        } ) };

        // Busy means that another view's network is being made: this frame stays as it was drawn.
        mHasNetworkColor = result == rhi::DenoiserResult::eSuccess;
        mHasNetworkHistory = mHasNetworkColor;

        if ( result == rhi::DenoiserResult::eFailed ) {
            mNetworkError = context.GetDenoiserError( mNetwork );
            mIsNetworkReady = false;
        }
    }

    auto TemporalModule::RegisterNetworkOutput( FrameGraph &graph ) -> void {
        const auto source{ graph.GetData<TemporalModuleInfo>().mNetworkColor };
        const auto target{ graph.GetData<GeomShadingModuleInfo>().mColorImage };

        graph.AddTask( FGTask::Transfer( "Dlaa_Output", kPassGroup )
            .CopySource( source )
            .CopyDestination( target )
            .RunsWhen( [this] { return mCamera != nullptr; } )
            .Executes( [this, source, target]( TransferContext &context ) {
                if ( !mHasNetworkColor ) {
                    return;
                }

                const rhi::TextureSlice slice{
                    .mWidth = mSize.x,
                    .mHeight = mSize.y,
                    .mDepth = 1,
                };
                context.CopyTexture( source, slice, target, slice );
            } ) );
    }

    auto TemporalModule::GetNetworkError() const -> const eastl::string & {
        return mNetworkError;
    }

    auto TemporalModule::GetFilmShift() const -> float2 {
        return mFilmShift;
    }

    auto TemporalModule::GetFilmShiftMatrix() const -> float4x4 {
        // Pixels to clip space, whose y points up.
        const float2 shift{ float2{ 2.0f, -2.0f } * mFilmShift / float2{ mSize } };
        return glm::translate( float4x4{ 1.0f }, float3{ shift, 0.0f } );
    }

    auto TemporalModule::GetHistorySize() const -> uint2 {
        return mSize * ( mQuality == TemporalQuality::eUltra ? kUltraHistoryScale : 1u );
    }

    // =================================================
    // Anti-aliasing of edges
    // =================================================

    SmaaModule::SmaaModule( const rhi::RenderResolution resolution )
        : mSize{ rhi::GetRenderDimensions( resolution ) } {
    }

    auto SmaaModule::RegisterPasses( FrameGraph &graph, const DisplayEncoding encoding ) -> void {
        MKT_BEGIN_PROFILER();

        const bool isPq{ encoding == DisplayEncoding::ePq };
        auto &picture{ graph.GetOrCreate<GeomShadingModuleInfo>().mTonemapColor };
        const auto source{ picture };

        mEdges = graph.CreateTransient( GetImageDescription( "Smaa_Edges", mSize, rhi::Format::eRG8_UNORM ) );
        mWeights = graph.CreateTransient( GetImageDescription( "Smaa_Weights", mSize, rhi::Format::eRGBA8_UNORM ) );
        const auto output{ graph.Create( GetImageDescription( "Smaa_Color", mSize, isPq ? rhi::Format::eR10G10B10A2_UNORM : rhi::Format::eRGBA8_UNORM )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess | rhi::TextureUsageFlagsBits::RenderTarget ) ) };

        const auto edgePipeline{ graph.CreateCompute( "Smaa_EdgePipeline", "SmaaEdges_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Smaa_Edges", kPassGroup )
            .Reads( source )
            .Writes( mEdges )
            .Executes( [this, source, edgePipeline, isPq]( ComputeContext &context ) {
                // Matches SmaaParameters in SmaaEdges_Comp.slang.
                struct Parameters {
                    uint2 mSize{};
                    u32 mColor{};
                    u32 mOutput{};
                    f32 mThreshold{};
                };

                context.Bind( edgePipeline );
                context.SetParameters( Parameters{
                    .mSize = mSize,
                    .mColor = context.GetSRV( source ),
                    .mOutput = context.GetUAV( mEdges ),
                    .mThreshold = isPq ? kSmaaPqThreshold : kSmaaThreshold,
                } );
                context.DispatchThreads( mSize, kImageGroupSide );
            } ) );

        const auto weightPipeline{ graph.CreateCompute( "Smaa_WeightPipeline", "SmaaWeights_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Smaa_Weights", kPassGroup )
            .Reads( mEdges )
            .Writes( mWeights )
            .Executes( [this, weightPipeline]( ComputeContext &context ) {
                // Matches SmaaParameters in SmaaWeights_Comp.slang.
                struct Parameters {
                    uint2 mSize{};
                    u32 mEdges{};
                    u32 mOutput{};
                };

                context.Bind( weightPipeline );
                context.SetParameters( Parameters{
                    .mSize = mSize,
                    .mEdges = context.GetSRV( mEdges ),
                    .mOutput = context.GetUAV( mWeights ),
                } );
                context.DispatchThreads( mSize, kImageGroupSide );
            } ) );

        const auto blendPipeline{ graph.CreateCompute( "Smaa_BlendPipeline", "SmaaBlend_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Smaa_Blend", kPassGroup )
            .Reads( source )
            .Reads( mWeights )
            .Writes( output )
            .Executes( [this, source, output, blendPipeline, isPq]( ComputeContext &context ) {
                // Matches SmaaParameters in SmaaBlend_Comp.slang.
                struct Parameters {
                    uint2 mSize{};
                    u32 mColor{};
                    u32 mWeights{};
                    u32 mOutput{};
                    u32 mIsSrgb{};
                };

                context.Bind( blendPipeline );
                context.SetParameters( Parameters{
                    .mSize = mSize,
                    .mColor = context.GetSRV( source ),
                    .mWeights = context.GetSRV( mWeights ),
                    .mOutput = context.GetUAV( output ),
                    .mIsSrgb = isPq ? 0u : 1u,
                } );
                context.DispatchThreads( mSize, kImageGroupSide );
            } ) );

        picture = output;
    }

    // =================================================
    // Motion blur
    // =================================================

    // base/MotionBlur_Helpers.slang.
    static constexpr u32 kTileSide{ 32 };

    MotionBlurModule::MotionBlurModule( const rhi::RenderResolution resolution )
        : mSize{ rhi::GetRenderDimensions( resolution ) } {
    }

    auto MotionBlurModule::Prepare( const ViewFrame &frame ) -> void {
        mShutter = frame.mSettings.mMotionBlur.mShutterAngle / kFullShutterAngle;
    }

    auto MotionBlurModule::GetTileCount() const -> uint2 {
        return ( mSize + kTileSide - 1u ) / kTileSide;
    }

    auto MotionBlurModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        const auto motion{ graph.GetData<TemporalModuleInfo>().mMotion };
        const auto tiles{ GetTileCount() };
        mTiles = graph.CreateTransient( FGTextureDescription{}
            .SetName( "MotionBlur_Tiles" )
            .SetWidth( tiles.x )
            .SetHeight( tiles.y )
            .SetFormat( rhi::Format::eRG16_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );

        const auto tilePipeline{ graph.CreateCompute( "MotionBlur_TilePipeline", "MotionBlurTiles_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "MotionBlur_Tiles", kPassGroup )
            .Reads( motion )
            .Writes( mTiles )
            .Executes( [this, motion, tilePipeline]( ComputeContext &context ) {
                // Matches MotionBlurParameters in MotionBlurTiles_Comp.slang.
                struct Parameters {
                    uint2 mSize{};
                    u32 mMotion{};
                    u32 mOutput{};
                    f32 mShutter{};
                };

                context.Bind( tilePipeline );
                context.SetParameters( Parameters{
                    .mSize = mSize,
                    .mMotion = context.GetSRV( motion ),
                    .mOutput = context.GetUAV( mTiles ),
                    .mShutter = mShutter,
                } );
                context.DispatchThreads( GetTileCount(), kImageGroupSide );
            } ) );

        // Later passes draw over the result and read it back.
        auto &color{ graph.GetOrCreate<DepthOfFieldModuleInfo>().mColor };
        const auto source{ color };
        const auto output{ graph.Create( FGTextureDescription{}
            .SetName( "MotionBlur_Color" )
            .SetWidth( mSize.x )
            .SetHeight( mSize.y )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess | rhi::TextureUsageFlagsBits::RenderTarget |
                       rhi::TextureUsageFlagsBits::CopySource ) ) };
        const auto pipeline{ graph.CreateCompute( "MotionBlur_Pipeline", "MotionBlur_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "MotionBlur", kPassGroup )
            .Reads( source )
            .Reads( motion )
            .Reads( mTiles )
            .Writes( output )
            .Executes( [this, motion, source, output, pipeline]( ComputeContext &context ) {
                // Matches MotionBlurParameters in MotionBlur_Comp.slang.
                struct Parameters {
                    uint2 mSize{};
                    u32 mColor{};
                    u32 mMotion{};
                    u32 mTiles{};
                    u32 mOutput{};
                    f32 mShutter{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mSize = mSize,
                    .mColor = context.GetSRV( source ),
                    .mMotion = context.GetSRV( motion ),
                    .mTiles = context.GetSRV( mTiles ),
                    .mOutput = context.GetUAV( output ),
                    .mShutter = mShutter,
                } );
                context.DispatchThreads( mSize, kImageGroupSide );
            } ) );

        color = output;
    }

}// namespace mikoto::graphics
