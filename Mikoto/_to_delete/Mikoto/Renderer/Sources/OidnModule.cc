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
#include <Renderer/ForwardRenderer/Passes/OidnModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>

namespace mikoto::renderer {

    // https://github.com/nvpro-samples/vk_oidn/blob/main/docs/architecture.md
    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    struct OidnModule::State final {
        eastl::string mError{};
        bool mInitialized{};
        bool mReady{};
        bool mExecuted{};
        bool mHasResult{};
        bool mFilterEnabled{ true };
        FGDenoiserHandle mDenoiser{};
        FGTextureHandle mInput{};
        FGTextureHandle mOutput{};
        core::u32 mWidth{};
        core::u32 mHeight{};
    };

    OidnModule::OidnModule( RenderResolution resolution )
        : OidnModule{ rhi::GetRenderDimensions( resolution ) } {
    }

    OidnModule::OidnModule( core::uint2 dimensions )
        : mState{ eastl::make_unique<State>() }, mDimensions{ dimensions } {
    }

    OidnModule::~OidnModule() = default;

    auto OidnModule::SetSettings( DenoiserSettings settings ) -> void {
        mSettings = settings;
    }

    auto OidnModule::IsActive() const -> bool {
        return mSettings.mEnabled && mState->mReady && mState->mHasResult;
    }

    auto OidnModule::GetError() const -> const eastl::string & {
        return mState->mError;
    }

    auto OidnModule::Prepare( const RayTracingModule &rays ) -> void {
        mState->mReady = mSettings.mEnabled && mState->mError.empty() && rays.IsReady();
    }

    auto OidnModule::SetFilterEnabled( const bool enabled ) -> void {
        mState->mFilterEnabled = enabled;
    }

    auto OidnModule::HasFiltered() const -> bool {
        return mState->mExecuted;
    }

    auto OidnModule::RegisterFilterPasses( FrameGraph &graph, const FGTextureHandle input, const bool reconstruction ) -> FGTextureHandle {
        auto &state{ *mState };
        const auto width{ mDimensions.x };
        const auto height{ mDimensions.y };
        state.mWidth = static_cast<core::u32>( width );
        state.mHeight = static_cast<core::u32>( height );
        state.mInput = input;

        state.mOutput = graph.Create( FGTextureDescription{}
            .SetName( "OIDN_FilteredHDR" )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( Format::eRGBA32_FLOAT )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | 
                TextureUsageFlagsBits::UnorderedAccess ) );

        state.mDenoiser = graph.Create( FGDenoiserDescription{}
            .SetName( "OIDN_ViewState" )
            .SetType( ImageDenoiserType::eOidn )
            .SetQuality( static_cast<ImageDenoiserQuality>( mSettings.mOidnQuality ) )
            .SetInputSize( { state.mWidth, state.mHeight } )
            .SetOutputSize( { state.mWidth, state.mHeight } ) );

        graph.AddTask( FGTask::Compute( "OIDN_Initialize" )
            .Uses( FGPipelineStage::eCopy, mState->mDenoiser, FGResourceAccess::eWrite )
            .Uses( FGPipelineStage::eComputeShader, mState->mDenoiser, FGResourceAccess::eWrite )
            .Executes( [this]( ComputeContext &context, core::Blackboard & ) {
                mState->mInitialized = context.InitializeDenoiser( mState->mDenoiser );
                mState->mHasResult = false;
                mState->mError = context.GetDenoiserError( mState->mDenoiser );
            } ) );
        graph.SetExecutionPolicy( "OIDN_Initialize", FGExecutionPolicy::eOnce );

        // Read-only storage access gives the SDK GENERAL layout without making
        // the noisy input a writer in the graph's dependency/version tracking.
        graph.AddTask( FGTask::Compute( "OIDN_Filter" )
            .Uses( FGPipelineStage::eComputeShader, mState->mDenoiser, FGResourceAccess::eWrite )
            .ReadsStorage( mState->mInput )
            .Writes( mState->mOutput )
            .Executes( [this, reconstruction]( ComputeContext &context, core::Blackboard &blackboard ) {
                auto &state{ *mState };
                state.mExecuted = false;
                const auto &rays{ blackboard.Get<RayTracingInfo>() };
                const bool inputReady{ reconstruction ? rays.mReconstructionReady : rays.mTraceOutputsReady };
                if ( !state.mInitialized || !state.mReady || !state.mFilterEnabled || !inputReady ) {
                    return;
                }
                const FGDenoiserDispatch dispatch{
                    .mColor = state.mInput,
                    .mOutput = state.mOutput,
                };
                const auto result{ context.DispatchDenoiser( state.mDenoiser, dispatch ) };
                state.mExecuted = result == DenoiserResult::eSuccess;
                if ( !state.mExecuted ) {
                    state.mError = context.GetDenoiserError( state.mDenoiser );
                    state.mReady = false;
                }
            } ) );

        return state.mOutput;
    }

    auto OidnModule::RegisterPasses( FrameGraph &graph, bool pathTracing ) -> void {
        if ( !mSettings.mEnabled ) {
            return;
        }

        const auto &rays{ graph.GetData<RayTracingInfo>() };
        RegisterFilterPasses( graph, pathTracing ? rays.mDirect : rays.mIndirect, false );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "OIDN_CompositePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "Oidn_Composite.slang", FGStageType::eCompute ) ) };

        graph.AddTask( FGTask::Compute( "OIDN_Composite" )
            .Reads( mState->mOutput )
            .Writes( mState->mInput )
            .Executes( [this, pipeline]( ComputeContext &context, core::Blackboard & ) {
                if ( !mState->mExecuted ) {
                    return;
                }

                struct Parameters {
                    core::u32 mFiltered{};
                    core::u32 mOutput{};
                    core::u32 mWidth{};
                    core::u32 mHeight{};
                    core::f32 mSplit{};
                } parameters{
                    .mFiltered = context.GetSRV( mState->mOutput ),
                    .mOutput = context.GetUAV( mState->mInput ),
                    .mWidth = mState->mWidth,
                    .mHeight = mState->mHeight,
                    .mSplit = mSettings.mSplitScreen,
                };

                // Rebind Mikoto's pipeline, descriptor table and push constants
                // after the RHI denoiser dispatch changed those bindings.
                context.Bind( pipeline );
                context.SetParameters( parameters );

                constexpr core::u32 groupSide{ 8 };

                const u32 x{ ( parameters.mWidth + groupSide - 1 ) / groupSide };
                const u32 y{ ( parameters.mHeight + groupSide - 1 ) / groupSide };
                const u32 z{ 1u };

                context.Dispatch( x, y, z );

                mState->mHasResult = true;
            } ) );
    }
}
