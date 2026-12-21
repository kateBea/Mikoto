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

#include <chrono>
#include <cstring>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/DlssModule.hh>
#include <Renderer/ForwardRenderer/Passes/OidnModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>

#include <Scene/Camera.hh>

namespace mikoto::renderer {
    using namespace rhi;

    // The hand-off to OIDN blends the filtered image in over this many frames, so the switch
    // from RR's output does not pop.
    static constexpr core::u32 kHandOffBlendFrames{ 8 };
    static constexpr core::u32 kImageGroupSide{ 8 };

    struct DlssModule::State final {
        FGDenoiserHandle mDenoiser{};
        DenoiserFrameParameters mEvaluation{};
        bool mInitialized{};
        DlssInputs mInputs{};
        FGTextureHandle mReconstructed{};
        FGTextureHandle mOutput{};
        core::uint2 mInputSize{};
        core::uint2 mOutputSize{};
        const scene::World *mScene{};
        const scene::Camera *mCamera{};
        core::float4x4 mProjection{ 1.0f };
        core::u64 mTopologyRevision{};
        core::u32 mResetRevision{};
        bool mClearGlass{};
        bool mHistoryValid{};
        bool mExecuted{};
        bool mReady{};

        // The hand-off to OIDN: RR's input accumulated while the view holds still, its weight this
        // frame ( this frame's samples over all since the view changed ), and the blend's progress.
        OidnModule *mHandOff{};
        FGTextureHandle mHandOffAccumulation{};
        FGTextureHandle mHandOffFiltered{};
        core::f32 mAccumulationWeight{ 1.0f };
        core::u32 mHandOffFrames{};
        bool mHandingOff{};

        eastl::string mError{};
        std::chrono::steady_clock::time_point mLastPreparation{};
    };

    DlssModule::DlssModule( RenderResolution inputResolution, RenderResolution viewportResolution )
        : DlssModule{ GetRenderDimensions( inputResolution ), GetRenderDimensions( viewportResolution ) } {
    }

    DlssModule::DlssModule( core::uint2 inputSize, core::uint2 outputSize )
        : mState{ eastl::make_unique<State>() }, mInputSize{ inputSize }, mOutputSize{ outputSize } {
    }

    DlssModule::~DlssModule() = default;

    auto DlssModule::SetSettings( const DenoiserSettings &settings ) -> void {
        mSettings = settings;
    }

    auto DlssModule::GetOutput() const -> FGTextureHandle {
        return mState->mOutput;
    }

    auto DlssModule::IsActive() const -> bool {
        return mSettings.mEnabled && mState->mExecuted;
    }

    auto DlssModule::IsHandingOff() const -> bool {
        return mState->mHandingOff;
    }

    auto DlssModule::GetError() const -> const eastl::string & {
        return mState->mError;
    }

    auto DlssModule::Prepare( const scene::World *scene, const scene::Camera *camera, const RayTracingModule &rays ) -> void {
        auto &state{ *mState };
        mRays = MKT_ADDRESSOF( rays );

        state.mReady = false;
        if ( !camera ) {
            state.mHistoryValid = false;
            return;
        }
        // View motion retains history. Cuts/reset requests, scene/topology changes
        // and projection changes invalidate it; graph replacement covers resizing.
        const auto projection{ camera->GetProjection() };
        if ( state.mScene != scene || state.mCamera != camera || state.mProjection != projection ||
             state.mTopologyRevision != rays.GetTopologyRevision() || state.mResetRevision != mSettings.mResetRevision || state.mClearGlass != mSettings.mDlssClearGlass ) {
            state.mHistoryValid = false;
        }

        state.mScene = scene;
        state.mCamera = camera;
        state.mProjection = projection;
        state.mTopologyRevision = rays.GetTopologyRevision();
        state.mResetRevision = mSettings.mResetRevision;
        state.mClearGlass = mSettings.mDlssClearGlass;

        const auto viewRowMajor{ glm::transpose( camera->GetViewMatrix() ) };
        const auto projectionRowMajor{ glm::transpose( projection ) };
        
        std::memcpy( state.mEvaluation.mWorldToView.data(), &viewRowMajor, sizeof( viewRowMajor ) );
        std::memcpy( state.mEvaluation.mViewToClip.data(), &projectionRowMajor, sizeof( projectionRowMajor ) );
        
        const auto now{ std::chrono::steady_clock::now() };
        constexpr float initialFrameTimeMilliseconds{ 1000.0f / 60.0f };
        
        state.mEvaluation.mFrameTimeMilliseconds = state.mLastPreparation == std::chrono::steady_clock::time_point{}
            ? initialFrameTimeMilliseconds : std::chrono::duration<float, std::milli>( now - state.mLastPreparation ).count();
        state.mLastPreparation = now;
        state.mReady = mSettings.mEnabled && rays.IsReady();

        // The still view's samples, this frame's included: the accumulation restarts when the view
        // changes ( RayTracingModule::ResetAccumulation ), and the hand-off follows the count.
        const core::u32 active{ glm::max( rays.GetActivePathSamples(), 1u ) };
        const core::u32 total{ rays.GetStillPathSamples() + active };
        state.mAccumulationWeight = static_cast<core::f32>( active ) / static_cast<core::f32>( total );
        state.mHandingOff = mSettings.mHandOffSamples > 0 && total >= mSettings.mHandOffSamples;
        state.mHandOffFrames = state.mHandingOff ? glm::min( state.mHandOffFrames + 1, kHandOffBlendFrames ) : 0;
    }

    auto DlssModule::RegisterPasses( FrameGraph &graph, OidnModule *handOff ) -> void {
        if ( !mSettings.mEnabled ) {
            return;
        }

        auto &state{ *mState };
        state.mInputs = graph.GetData<RayTracingInfo>().mReconstruction;
        
        if ( !state.mInputs.mNoisyColor.mHandle ) {
            return;
        }

        const auto inputWidth{ mInputSize.x };
        const auto inputHeight{ mInputSize.y };
        const auto outputWidth{ mOutputSize.x };
        const auto outputHeight{ mOutputSize.y };
        state.mInputSize = { inputWidth, inputHeight };
        state.mOutputSize = { outputWidth, outputHeight };

        state.mReconstructed = graph.Create( FGTextureDescription{}
            .SetName( "DLSS_ReconstructedHDR" )
            .SetWidth( outputWidth )
            .SetHeight( outputHeight )
            .SetFormat( Format::eRGBA32_FLOAT )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
        state.mOutput = graph.Create( FGTextureDescription{}
            .SetName( "DLSS_ViewportHDR" )
            .SetWidth( outputWidth )
            .SetHeight( outputHeight )
            .SetFormat( Format::eRGBA32_FLOAT )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );

        state.mDenoiser = graph.Create( FGDenoiserDescription{}
            .SetName( "DLSS_ViewState" )
            .SetType( ImageDenoiserType::eDlssRayReconstruction )
            .SetPreset( mSettings.mDlssPreset )
            .SetInputSize( state.mInputSize )
            .SetOutputSize( state.mOutputSize ) );

        // Initialization writes the opaque weights/feature resource. Evaluation
        // writes its temporal history, so the graph orders and synchronizes both.
        graph.AddTask( FGTask::Compute( "DLSS_Initialize" )
            .Uses( FGPipelineStage::eCopy, mState->mDenoiser, FGResourceAccess::eWrite )
            .Uses( FGPipelineStage::eComputeShader, mState->mDenoiser, FGResourceAccess::eWrite )
            .Executes( [this]( ComputeContext &context, core::Blackboard & ) {
                mState->mInitialized = context.InitializeDenoiser( mState->mDenoiser );
                mState->mHistoryValid = false;
                mState->mError = context.GetDenoiserError( mState->mDenoiser );
            } ) );

        graph.SetExecutionPolicy( "DLSS_Initialize", FGExecutionPolicy::eOnce );

        {
            auto task{ FGTask::Compute( "DLSS_Reconstruct" ) };

            task.Uses( FGPipelineStage::eComputeShader, mState->mDenoiser, FGResourceAccess::eWrite );

            for ( const auto texture: mState->mInputs.GetTextures() ) {
                task.ReadsStorage( texture );
            }

            task.Writes( mState->mReconstructed );

            graph.AddTask( task.Executes( [this]( ComputeContext &context, core::Blackboard &blackboard ) {
                auto &state{ *mState };
                state.mExecuted = false;

                if ( !state.mInitialized || !state.mReady || !blackboard.Get<RayTracingInfo>().mReconstructionReady ) {
                    state.mHistoryValid = false;
                    return;
                }

                const auto &guides{ mRays->GetReconstructionData() };
                state.mEvaluation.mJitter = { guides.mJitter.x, guides.mJitter.y };
                state.mEvaluation.mReset = !state.mHistoryValid || guides.mJitter.z == 0.0f;
                const FGDenoiserDispatch dispatch{
                    .mColor = state.mInputs.mNoisyColor,
                    .mDiffuseAlbedo = state.mInputs.mDiffuseAlbedo,
                    .mSpecularAlbedo = state.mInputs.mSpecularAlbedo,
                    .mNormalRoughness = state.mInputs.mNormalRoughness,
                    .mDepth = state.mInputs.mDepth,
                    .mMotion = state.mInputs.mMotion,
                    .mOutput = state.mReconstructed,
                    .mFrame = state.mEvaluation,
                };

                const auto result{ context.DispatchDenoiser( state.mDenoiser, dispatch ) };

                state.mExecuted = result == DenoiserResult::eSuccess;
                state.mHistoryValid = state.mExecuted;
                if ( result == DenoiserResult::eFailed ) {
                    state.mError = context.GetDenoiserError( state.mDenoiser );
                    state.mReady = false;
                }
            } ) );
        }

        // The hand-off: RR's input accumulated at its own size, then filtered by OIDN while handing off.
        state.mHandOff = handOff;
        state.mHandOffFiltered = {};

        if ( handOff ) {
            state.mHandOffAccumulation = graph.Create( FGTextureDescription{}
                .SetName( "DLSS_HandOffAccumulation" )
                .SetWidth( inputWidth )
                .SetHeight( inputHeight )
                .SetFormat( Format::eRGBA32_FLOAT )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );

            const auto accumulate{ graph.Create( FGPipelineDescription{}
                .SetName( "DLSS_HandOffPipeline" )
                .SetPipelineType( PipelineType::eCompute )
                .PushShader( "Dlss_HandOff.slang", FGStageType::eCompute ) ) };

            graph.AddTask( FGTask::Compute( "DLSS_HandOffAccumulate" )
                .Reads( mState->mInputs.mNoisyColor )
                .Writes( mState->mHandOffAccumulation )
                .Executes( [this, accumulate]( ComputeContext &context, core::Blackboard &blackboard ) {
                    if ( !blackboard.Get<RayTracingInfo>().mReconstructionReady ) {
                        return;
                    }

                    struct Parameters {
                        core::u32 mSource{};
                        core::u32 mAccumulation{};
                        core::u32 mWidth{};
                        core::u32 mHeight{};
                        core::f32 mWeight{};
                    } parameters{
                        .mSource = context.GetSRV( mState->mInputs.mNoisyColor ),
                        .mAccumulation = context.GetUAV( mState->mHandOffAccumulation ),
                        .mWidth = mState->mInputSize.x,
                        .mHeight = mState->mInputSize.y,
                        .mWeight = mState->mAccumulationWeight,
                    };
                    context.Bind( accumulate );
                    context.SetParameters( parameters );
                    context.Dispatch( ( parameters.mWidth + kImageGroupSide - 1 ) / kImageGroupSide,
                        ( parameters.mHeight + kImageGroupSide - 1 ) / kImageGroupSide, 1 );
                } ) );

            state.mHandOffFiltered = handOff->RegisterFilterPasses( graph, state.mHandOffAccumulation, true );
        }

        const auto sampler{ graph.Create( FGSamplerDescription{}
            .SetName( "DLSS_ResolveSampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) ) };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "DLSS_ResolvePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "Dlss_Resolve.slang", FGStageType::eCompute ) ) };

        // A busy/unsupported SDK still produces a defined viewport image. This
        // pass also restores Mikoto's pipeline/table bindings after the RHI denoiser dispatch.
        auto resolve{ FGTask::Compute( "DLSS_Resolve" ) };
        resolve.Reads( mState->mInputs.mNoisyColor )
            .Reads( mState->mReconstructed )
            .Writes( mState->mOutput );

        if ( state.mHandOffFiltered.mHandle ) {
            resolve.Reads( state.mHandOffFiltered );
        }

        graph.AddTask( resolve.Executes( [this, sampler, pipeline]( ComputeContext &context, core::Blackboard & ) {
            auto &state{ *mState };

            // OIDN's image weighs in only on frames it filtered, ramping up over kHandOffBlendFrames.
            const bool filtered{ state.mHandOff && state.mHandOffFiltered.mHandle && state.mHandOff->HasFiltered() };

            struct Parameters {
                core::u32 mSource{};
                core::u32 mOutput{};
                core::u32 mSampler{};
                core::u32 mWidth{};
                core::u32 mHeight{};
                core::u32 mHandOff{};
                core::f32 mHandOffWeight{};
            } parameters{
                .mSource = context.GetSRV( state.mExecuted ? state.mReconstructed : state.mInputs.mNoisyColor ),
                .mOutput = context.GetUAV( state.mOutput ),
                .mSampler = context.GetSampler( sampler ),
                .mWidth = state.mOutputSize.x,
                .mHeight = state.mOutputSize.y,
                .mHandOff = filtered ? context.GetSRV( state.mHandOffFiltered ) : 0u,
                .mHandOffWeight = filtered ? static_cast<core::f32>( state.mHandOffFrames ) / static_cast<core::f32>( kHandOffBlendFrames ) : 0.0f,
            };
            context.Bind( pipeline );
            context.SetParameters( parameters );
            context.Dispatch( ( parameters.mWidth + kImageGroupSide - 1 ) / kImageGroupSide,
                ( parameters.mHeight + kImageGroupSide - 1 ) / kImageGroupSide, 1 );
        } ) );
    }
}
