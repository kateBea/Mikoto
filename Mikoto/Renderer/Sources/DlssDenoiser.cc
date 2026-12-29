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
#include <Renderer/Denoising/DlssDenoiser.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>

#include <Scene/Camera.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    static constexpr f32 kFirstFrameMilliseconds{ 1000.0f / 60.0f };

    struct DlssDenoiser::State final {
        DenoiserFrame mFrame{};
        const RayTracingModule *mRays{};

        FGDenoiserHandle mDenoiser{};
        FGTextureHandle mOutput{};
        DenoiserFrameParameters mEvaluation{};

        // What the history was made with.
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        float4x4 mProjection{ 1.0f };
        u64 mTopologyRevision{};
        u32 mResetRevision{};
        bool mFollowsClearSurfaces{};
        bool mIsHistoryValid{};

        std::chrono::steady_clock::time_point mLastPreparation{};
        eastl::string mError{};
        bool mIsInitialized{};
        bool mIsReady{};
        bool mHasOutput{};
    };

    DlssDenoiser::DlssDenoiser()
        : mState{ eastl::make_unique<State>() } {
    }

    DlssDenoiser::~DlssDenoiser() = default;

    auto DlssDenoiser::SetSettings( const DenoiserSettings &settings ) -> void {
        mSettings = settings;
    }

    auto DlssDenoiser::GetOutput() const -> FGTextureHandle {
        return mState->mOutput;
    }

    auto DlssDenoiser::HasOutput() const -> bool {
        return mState->mHasOutput;
    }

    auto DlssDenoiser::GetError() const -> const eastl::string & {
        return mState->mError;
    }

    auto DlssDenoiser::Shutdown() -> void {
        mState = eastl::make_unique<State>();
    }

    auto DlssDenoiser::Prepare( const DenoiserView &view ) -> void {
        auto &state{ *mState };
        state.mRays = view.mRays;
        state.mIsReady = false;

        if ( !view.mCamera ) {
            state.mIsHistoryValid = false;
            return;
        }

        // Moving keeps the history. Another scene, camera or projection, and a reset, drop it.
        const auto projection{ view.mCamera->GetProjection() };

        if ( state.mWorld != view.mWorld || state.mCamera != view.mCamera || state.mProjection != projection ||
             state.mTopologyRevision != view.mRays->GetTopologyRevision() || state.mResetRevision != mSettings.mResetRevision ||
             state.mFollowsClearSurfaces != mSettings.mFollowsClearSurfaces ) {
            state.mIsHistoryValid = false;
        }

        state.mWorld = view.mWorld;
        state.mCamera = view.mCamera;
        state.mProjection = projection;
        state.mTopologyRevision = view.mRays->GetTopologyRevision();
        state.mResetRevision = mSettings.mResetRevision;
        state.mFollowsClearSurfaces = mSettings.mFollowsClearSurfaces;

        const auto viewRows{ glm::transpose( view.mCamera->GetViewMatrix() ) };
        const auto projectionRows{ glm::transpose( projection ) };
        std::memcpy( state.mEvaluation.mWorldToView.data(), &viewRows, sizeof( viewRows ) );
        std::memcpy( state.mEvaluation.mViewToClip.data(), &projectionRows, sizeof( projectionRows ) );

        const auto now{ std::chrono::steady_clock::now() };
        const bool isFirst{ state.mLastPreparation == std::chrono::steady_clock::time_point{} };
        state.mEvaluation.mFrameTimeMilliseconds = isFirst ? kFirstFrameMilliseconds
            : std::chrono::duration<f32, std::milli>( now - state.mLastPreparation ).count();
        state.mLastPreparation = now;
        state.mEvaluation.mExposure = view.mExposure;
        state.mIsReady = view.mRays->IsReady();
    }

    auto DlssDenoiser::Initialize( FrameGraph &graph, IGpuDevice &, const DenoiserFrame &frame ) -> void {
        auto &state{ *mState };
        state.mFrame = frame;

        state.mOutput = graph.Create( FGTextureDescription{}
            .SetName( "DLSS_Output" )
            .SetWidth( frame.mOutputSize.x )
            .SetHeight( frame.mOutputSize.y )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );

        state.mDenoiser = graph.Create( FGDenoiserDescription{}
            .SetName( "DLSS_ViewState" )
            .SetType( ImageDenoiserType::eDlssRayReconstruction )
            .SetPreset( mSettings.mDlssPreset )
            .SetInputSize( frame.mInputSize )
            .SetOutputSize( frame.mOutputSize ) );

        // Starting writes the network's weights, every evaluation its history: the graph orders them.
        graph.AddTask( FGTask::Compute( "DLSS_Initialize", kPassGroup )
            .Uses( FGPipelineStage::eCopy, state.mDenoiser, FGResourceAccess::eWrite )
            .Uses( FGPipelineStage::eComputeShader, state.mDenoiser, FGResourceAccess::eWrite )
            .Executes( [this]( ComputeContext &context, Blackboard & ) {
                mState->mIsInitialized = context.InitializeDenoiser( mState->mDenoiser );
                mState->mIsHistoryValid = false;
                mState->mError = context.GetDenoiserError( mState->mDenoiser );
            } ) );
        graph.SetExecutionPolicy( "DLSS_Initialize", FGExecutionPolicy::eOnce );

        auto task{ FGTask::Compute( "DLSS_Reconstruct", kPassGroup ) };
        task.Uses( FGPipelineStage::eComputeShader, state.mDenoiser, FGResourceAccess::eWrite )
            .ReadsStorage( frame.mSignals.mColor )
            .Writes( state.mOutput );

        for ( const auto guide: frame.mGuides.GetTextures() ) {
            task.ReadsStorage( guide );
        }

        graph.AddTask( task.Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
            auto &state{ *mState };
            state.mHasOutput = false;

            if ( !state.mIsInitialized || !state.mIsReady || !blackboard.Get<RayTracingInfo>().mTraceOutputsReady ) {
                state.mIsHistoryValid = false;
                return;
            }

            const auto &jitter{ state.mRays->GetDenoiserRayData().mJitter };
            state.mEvaluation.mJitter = { jitter.x, jitter.y };
            state.mEvaluation.mReset = !state.mIsHistoryValid || jitter.z == 0.0f;

            const auto &guides{ state.mFrame.mGuides };
            const FGDenoiserDispatch dispatch{
                .mColor = state.mFrame.mSignals.mColor,
                .mDiffuseAlbedo = guides.mDiffuseAlbedo,
                .mSpecularAlbedo = guides.mSpecularAlbedo,
                .mNormalRoughness = guides.mNormalRoughness,
                .mDepth = guides.mDepth,
                .mMotion = guides.mMotion,
                .mSpecularHitDistance = guides.mSpecularHitDistance,
                .mOutput = state.mOutput,
                .mFrame = state.mEvaluation,
            };

            const auto result{ context.DispatchDenoiser( state.mDenoiser, dispatch ) };
            state.mHasOutput = result == DenoiserResult::eSuccess;
            state.mIsHistoryValid = state.mHasOutput;

            if ( result == DenoiserResult::eFailed ) {
                state.mError = context.GetDenoiserError( state.mDenoiser );
                state.mIsReady = false;
            }
        } ) );
    }
}// namespace mikoto::renderer
