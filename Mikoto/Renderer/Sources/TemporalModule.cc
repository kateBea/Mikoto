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

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/TemporalModule.hh>

#include <Scene/Camera.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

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

    static auto CreateComputePipeline( FrameGraph &graph, cstr name, cstr shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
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

    static auto DispatchOver( ComputeContext &context, uint2 size ) -> void {
        const auto groups{ ( size + kImageGroupSide - 1u ) / kImageGroupSide };
        context.Dispatch( groups.x, groups.y, 1 );
    }

    TemporalModule::TemporalModule( rhi::RenderResolution resolution, TemporalQuality quality )
        : mSize{ rhi::GetRenderDimensions( resolution ) },
          mQuality{ quality } {
    }

    auto TemporalModule::SetSharpness( const f32 sharpness ) -> void {
        mSharpness = sharpness;
    }

    auto TemporalModule::SetExposure( const f32 exposure ) -> void {
        mExposure = exposure;
    }

    auto TemporalModule::Prepare( const scene::World *scene, const scene::Camera *camera, const bool moves ) -> void {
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
    }

    auto TemporalModule::RegisterOpaqueCopy( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TemporalModuleInfo>() };
        info.mOpaqueColor = graph.CreateTransient( GetImageDescription( "Temporal_OpaqueColor", mSize, rhi::Format::eRGBA16_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );

        graph.AddTask( FGTask::Transfer( "Temporal_OpaqueCopy" )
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

    auto TemporalModule::RegisterMotionPasses( FrameGraph &graph ) -> void {
        RegisterFrameUpload( graph );
        RegisterMotion( graph );
    }

    auto TemporalModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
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

        graph.AddTask( FGTask::Transfer( "Temporal_Upload" )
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

    auto TemporalModule::RegisterMotion( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TemporalModuleInfo>() };
        info.mMotion = graph.Create( GetImageDescription( "Temporal_Motion", mSize, rhi::Format::eRGBA16_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess | rhi::TextureUsageFlagsBits::RenderTarget ) );
        info.mDistance = graph.Create( GetImageDescription( "Temporal_Distance", mSize, rhi::Format::eR32_FLOAT ) );
        info.mPreviousDistance = graph.Create( GetImageDescription( "Temporal_PreviousDistance", mSize, rhi::Format::eR32_FLOAT ) );

        const auto pipeline{ CreateComputePipeline( graph, "Temporal_MotionPipeline", "TemporalMotion_Comp.slang" ) };
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        auto task{ FGTask::Compute( "Temporal_Motion" ) };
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
                DispatchOver( context, mSize );
            } ) );
    }

    auto TemporalModule::RegisterResolve( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<TemporalModuleInfo>() };
        info.mResolved = graph.Create( GetImageDescription( "Temporal_Resolved", GetHistorySize(), rhi::Format::eRGBA16_FLOAT ) );
        info.mHistory = graph.Create( GetImageDescription( "Temporal_History", GetHistorySize(), rhi::Format::eRGBA16_FLOAT ) );

        const auto pipeline{ CreateComputePipeline( graph, "Temporal_ResolvePipeline", "TemporalResolve_Comp.slang" ) };
        const auto sampler{ CreateLinearSampler( graph ) };

        graph.AddTask( FGTask::Compute( "Temporal_Resolve" )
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
                DispatchOver( context, GetHistorySize() );
            } ) );

        // The next frame's past, by exchanging storage.
        graph.SwapTexturesAfterPass( "Temporal_Resolve", info.mDistance, info.mPreviousDistance );
    }

    auto TemporalModule::RegisterOutput( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<TemporalModuleInfo>() };
        const auto pipeline{ CreateComputePipeline( graph, "Temporal_OutputPipeline", "TemporalOutput_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Temporal_Output" )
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
                DispatchOver( context, mSize );
            } ) );

        graph.SwapTexturesAfterPass( "Temporal_Output", info.mResolved, info.mHistory );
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
}
