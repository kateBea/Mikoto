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

// https://github.com/nvpro-samples/vk_oidn/blob/main/docs/architecture.md

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Denoising/OidnDenoiser.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    static constexpr u32 kGroupSide{ 8 };

    struct OidnDenoiser::State final {
        DenoiserFrame mFrame{};
        DenoiserView mView{};

        FGDenoiserHandle mDenoiser{};
        FGTextureHandle mAlbedo{};
        FGTextureHandle mNormal{};
        FGTextureHandle mOutput{};

        // This frame's picture, and the one the result was filtered from.
        SampleProgress mProgress{};
        SampleProgress mFiltered{};

        eastl::string mError{};
        bool mIsInitialized{};
        bool mIsReady{};
        bool mHasOutput{};
    };

    // Filtering a picture that is still building up is only worth it when it has clearly less noise:
    // every doubling of its samples, and once when it is finished.
    static auto IsFilterDue( const SampleProgress &now, const SampleProgress &filtered ) -> bool {
        const bool isBuildingUp{ now.mSamples != 0 && now.mRevision == filtered.mRevision };
        const bool isFinished{ now.mSamples == now.mLimit && filtered.mSamples != now.mLimit };
        return !isBuildingUp || isFinished || now.mSamples >= filtered.mSamples * 2;
    }

    OidnDenoiser::OidnDenoiser()
        : mState{ eastl::make_unique<State>() } {
    }

    OidnDenoiser::~OidnDenoiser() = default;

    auto OidnDenoiser::SetSettings( const DenoiserSettings &settings ) -> void {
        mSettings = settings;
    }

    auto OidnDenoiser::GetOutput() const -> FGTextureHandle {
        return mState->mOutput;
    }

    auto OidnDenoiser::HasOutput() const -> bool {
        return mState->mHasOutput;
    }

    auto OidnDenoiser::GetError() const -> const eastl::string & {
        return mState->mError;
    }

    auto OidnDenoiser::Shutdown() -> void {
        mState = eastl::make_unique<State>();
    }

    auto OidnDenoiser::Prepare( const DenoiserView &view ) -> void {
        auto &state{ *mState };
        state.mView = view;
        state.mIsReady = state.mError.empty() && view.mRays->IsReady();
        state.mProgress = view.mRays->GetSampleProgress();
    }

    auto OidnDenoiser::Initialize( FrameGraph &graph, IGpuDevice &, const DenoiserFrame &frame ) -> void {
        auto &state{ *mState };
        state.mFrame = frame;

        const auto createImage{ [&]( cstr name ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( frame.mInputSize.x )
                .SetHeight( frame.mInputSize.y )
                .SetFormat( Format::eRGBA16_FLOAT )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
        } };

        state.mOutput = createImage( "OIDN_Output" );
        state.mAlbedo = createImage( "OIDN_Albedo" );
        state.mNormal = createImage( "OIDN_Normal" );

        state.mDenoiser = graph.Create( FGDenoiserDescription{}
            .SetName( "OIDN_ViewState" )
            .SetType( ImageDenoiserType::eOidn )
            .SetQuality( static_cast<ImageDenoiserQuality>( mSettings.mOidnQuality ) )
            .SetInputSize( frame.mInputSize )
            .SetOutputSize( frame.mInputSize )
            .SetGuides( true ) );

        graph.AddTask( FGTask::Compute( "OIDN_Initialize", kPassGroup )
            .Uses( FGPipelineStage::eCopy, state.mDenoiser, FGResourceAccess::eWrite )
            .Uses( FGPipelineStage::eComputeShader, state.mDenoiser, FGResourceAccess::eWrite )
            .Executes( [this]( ComputeContext &context, Blackboard & ) {
                mState->mIsInitialized = context.InitializeDenoiser( mState->mDenoiser );
                mState->mHasOutput = false;
                mState->mError = context.GetDenoiserError( mState->mDenoiser );
            } ) );
        graph.SetExecutionPolicy( "OIDN_Initialize", FGExecutionPolicy::eOnce );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "OIDN_GuidesPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "Oidn_Guides.slang", FGStageType::eCompute ) ) };

        // The guides converge like the picture: averaged, they are worth many times the samples.
        graph.AddTask( FGTask::Compute( "OIDN_Guides", kPassGroup )
            .Reads( frame.mGuides.mDiffuseAlbedo )
            .Reads( frame.mGuides.mSpecularAlbedo )
            .Reads( frame.mGuides.mNormalRoughness )
            .Writes( state.mAlbedo )
            .Writes( state.mNormal )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &state{ *mState };
                const auto &guides{ state.mFrame.mGuides };
                const auto size{ state.mFrame.mInputSize };

                if ( !state.mIsReady || state.mView.mAccumulationWeight <= 0.0f || !blackboard.Get<RayTracingInfo>().mTraceOutputsReady ) {
                    return;
                }

                struct Parameters {
                    u32 mDiffuse{};
                    u32 mSpecular{};
                    u32 mNormal{};
                    u32 mOutputAlbedo{};
                    u32 mOutputNormal{};
                    u32 mWidth{};
                    u32 mHeight{};
                    f32 mWeight{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mDiffuse = context.GetSRV( guides.mDiffuseAlbedo ),
                    .mSpecular = context.GetSRV( guides.mSpecularAlbedo ),
                    .mNormal = context.GetSRV( guides.mNormalRoughness ),
                    .mOutputAlbedo = context.GetUAV( state.mAlbedo ),
                    .mOutputNormal = context.GetUAV( state.mNormal ),
                    .mWidth = size.x,
                    .mHeight = size.y,
                    .mWeight = state.mView.mAccumulationWeight,
                } );
                context.Dispatch( ( size.x + kGroupSide - 1 ) / kGroupSide, ( size.y + kGroupSide - 1 ) / kGroupSide, 1 );
            } ) );

        // Storage reads give the library the general layout without making it a writer of its inputs.
        graph.AddTask( FGTask::Compute( "OIDN_Filter", kPassGroup )
            .Uses( FGPipelineStage::eComputeShader, state.mDenoiser, FGResourceAccess::eWrite )
            .ReadsStorage( frame.mAccumulated )
            .ReadsStorage( state.mAlbedo )
            .ReadsStorage( state.mNormal )
            .Writes( state.mOutput )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                auto &state{ *mState };

                if ( !state.mIsInitialized || !state.mIsReady || !state.mView.mFiltersStillPicture ||
                     !blackboard.Get<RayTracingInfo>().mTraceOutputsReady ) {
                    state.mHasOutput = false;
                    return;
                }

                if ( state.mHasOutput && !IsFilterDue( state.mProgress, state.mFiltered ) ) {
                    return;
                }

                const FGDenoiserDispatch dispatch{
                    .mColor = state.mFrame.mAccumulated,
                    .mDiffuseAlbedo = state.mAlbedo,
                    .mNormalRoughness = state.mNormal,
                    .mOutput = state.mOutput,
                };

                const auto result{ context.DispatchDenoiser( state.mDenoiser, dispatch ) };
                state.mHasOutput = result == DenoiserResult::eSuccess;
                state.mFiltered = state.mProgress;

                if ( !state.mHasOutput ) {
                    state.mError = context.GetDenoiserError( state.mDenoiser );
                    state.mIsReady = false;
                }
            } ) );
    }
}// namespace mikoto::renderer
