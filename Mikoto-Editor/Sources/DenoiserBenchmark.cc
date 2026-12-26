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

#include <imgui.h>

#include <Core/String.hh>

#include <Renderer/Core/GpuProfileSummary.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>

#include <Text/LocalizationService.hh>

#include <Application/DenoiserBenchmark.hh>
#include <Application/ImageComparison.hh>
#include <Application/RendererTools.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr u32 kSampleCounts[]{ 1, 4, 16, 64 };
    static constexpr DenoiserComparison kDenoisers[]{ DenoiserComparison::eNoisy, DenoiserComparison::eNrd, DenoiserComparison::eOidn, DenoiserComparison::eDlss };

    // Enough frames to fill a denoiser's memory.
    static constexpr u32 kSettleFrames{ 64 };
    // A denoiser that has not started after this many frames does not run on this computer.
    static constexpr u32 kPatienceFrames{ 1200 };
    // The time is the middle of this many frames.
    static constexpr u32 kTimedFrames{ 32 };
    static constexpr eastl::string_view kDenoiserPassPrefixes[]{ "NRD_", "OIDN_", "DLSS_" };

    static auto GetName( const DenoiserComparison denoiser ) -> eastl::string {
        switch ( denoiser ) {
            case DenoiserComparison::eNrd:
                return "NRD";
            case DenoiserComparison::eOidn:
                return "OIDN";
            case DenoiserComparison::eDlss:
                return "DLSS";
            default:
                return MKT_LOC( "denoiser_table_none" );
        }
    }

    static auto GetBackend( const DenoiserComparison denoiser ) -> DenoiserBackend {
        switch ( denoiser ) {
            case DenoiserComparison::eNrd:
                return DenoiserBackend::eNrd;
            case DenoiserComparison::eDlss:
                return DenoiserBackend::eDlss;
            default:
                return DenoiserBackend::eOidn;
        }
    }

    static auto GetProfiler() -> GpuProfiler & {
        return RenderSystem::Get()->GetContext()->GetGpuProfiler();
    }

    // The passes of whichever denoiser ran, per frame.
    static auto GetDenoiserMilliseconds( const ISceneRenderer &renderer ) -> f64 {
        const auto *inspection{ renderer.GetGraphInspection() };

        if ( !inspection ) {
            return 0.0;
        }

        const auto captures{ GetNewestGpuCaptures( GetProfiler(), kTimedFrames ) };
        const auto summary{ SummarizeGpuProfile( captures, inspection->GetGpuView() ) };
        f64 milliseconds{};

        for ( const auto &group: summary.mGroups ) {
            for ( const auto &pass: group.mPasses ) {
                for ( const auto prefix: kDenoiserPassPrefixes ) {
                    if ( pass.mDepth == 0 && pass.mName.substr( 0, prefix.size() ) == prefix ) {
                        milliseconds += pass.mTiming.mMedian;
                    }
                }
            }
        }

        return milliseconds;
    }

    auto DenoiserBenchmark::IsRunning() const -> bool {
        return mIsRunning;
    }

    auto DenoiserBenchmark::HasResults() const -> bool {
        return !mTrials.empty();
    }

    auto DenoiserBenchmark::GetProgress() const -> f32 {
        return mTrials.empty() ? 0.0f : as<f32>( mCurrent ) / as<f32>( mTrials.size() );
    }

    auto DenoiserBenchmark::Stop() -> void {
        mIsRunning = false;
        mReference = {};
        mFirst.reset();
    }

    auto DenoiserBenchmark::Start( ISceneRenderer &renderer, const SceneRenderSettings &settings, ReferenceImage reference ) -> void {
        mSettings = settings;
        mReference = eastl::move( reference );
        mTrials.clear();
        mCurrent = 0;
        mIsRunning = true;

        for ( const auto denoiser: kDenoisers ) {
            for ( const auto samples: kSampleCounts ) {
                mTrials.push_back( Trial{ .mDenoiser = denoiser, .mSamples = samples } );
            }
        }

        BeginTrial( renderer );
    }

    auto DenoiserBenchmark::BeginTrial( ISceneRenderer &renderer ) -> void {
        const auto &trial{ mTrials[mCurrent] };
        auto &denoiser{ mSettings.mDenoiser };
        auto &tracing{ mSettings.mRayTracing };

        tracing.mPathTracingEnabled = true;
        tracing.mPathSampleBudget = PathSampleBudget::eFixed;
        tracing.mPathSamplesPerFrame = trial.mSamples;
        tracing.mPathAovsEnabled = false;
        tracing.mShaderSpecializationEnabled = false;

        denoiser.mEnabled = true;
        denoiser.mBackend = GetBackend( trial.mDenoiser );
        denoiser.mHandOffSamples = 0;
        denoiser.mAdaptiveSampling = false;
        denoiser.mDlssInputResolution = DlssInputResolution::eNative;

        // Without a denoiser: the noisy side of a comparison, over the whole picture.
        denoiser.mComparison = trial.mDenoiser == DenoiserComparison::eNoisy ? DenoiserComparison::eNoisy : DenoiserComparison::eOff;
        denoiser.mComparisonLine = 1.0f;

        renderer.ApplySettings( mSettings );
        renderer.ResetPathAccumulation();
        ( void )renderer.GetCapture()->TakeReferenceCapture();
        mFrames = 0;
        mWaitedFrames = 0;
        mIsCapturing = false;
        mFirst.reset();
    }

    auto DenoiserBenchmark::EndTrial( ISceneRenderer &renderer, const bool isMeasured ) -> void {
        const auto denoiser{ mTrials[mCurrent].mDenoiser };
        mTrials[mCurrent].mIsMeasured = isMeasured;
        ++mCurrent;

        // One that does not run with one sample does not run with more.
        while ( !isMeasured && mCurrent < mTrials.size() && mTrials[mCurrent].mDenoiser == denoiser ) {
            ++mCurrent;
        }

        if ( mCurrent == mTrials.size() ) {
            Stop();
            return;
        }

        BeginTrial( renderer );
    }

    auto DenoiserBenchmark::Update( ISceneRenderer &renderer, const ViewInputs &view ) -> void {
        if ( !mIsRunning ) {
            return;
        }

        auto &trial{ mTrials[mCurrent] };
        auto &capture{ *renderer.GetCapture() };
        GetProfiler().Request( GpuDetail::ePasses );

        const bool isReady{ !renderer.IsPreparing() && ( trial.mDenoiser == DenoiserComparison::eNoisy || GetDiagnostics( renderer ).IsDenoiserActive() ) };

        if ( isReady ) {
            ++mFrames;
        }
        else if ( ++mWaitedFrames > kPatienceFrames || !GetDiagnostics( renderer ).GetRayTracingError().empty() ) {
            EndTrial( renderer, false );
            return;
        }

        // Without a memory every frame stands alone.
        if ( mSettings.mDenoiser.mBackend == DenoiserBackend::eOidn ) {
            renderer.ResetPathAccumulation();
        }

        if ( mFrames >= kSettleFrames && !mIsCapturing ) {
            mIsCapturing = capture.RequestReferenceCapture();
        }

        renderer.PrepareView( view );
        renderer.Render();
        auto image{ capture.TakeReferenceCapture() };

        if ( !image ) {
            return;
        }

        mIsCapturing = false;

        if ( !mFirst ) {
            mFirst = eastl::move( *image );
            return;
        }

        trial.mError = ComputeRelativeMse( mReference, *mFirst );
        trial.mFlicker = ComputeRelativeMse( *mFirst, *image );
        trial.mMilliseconds = trial.mDenoiser == DenoiserComparison::eNoisy ? 0.0 : GetDenoiserMilliseconds( renderer );
        EndTrial( renderer, true );
    }

    auto DenoiserBenchmark::Draw() const -> void {
        constexpr i32 kColumns{ 5 };

        if ( mTrials.empty() || !ImGui::BeginTable( "DenoiserTable", kColumns, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        for ( const auto *key: { "denoiser_backend", "denoiser_table_samples", "denoiser_table_error", "denoiser_table_flicker", "denoiser_table_time" } ) {
            ImGui::TableSetupColumn( MKT_LOC( key ).c_str() );
        }

        ImGui::TableHeadersRow();

        for ( usize index{}; index < mCurrent; ++index ) {
            const auto &trial{ mTrials[index] };
            const bool isFirst{ trial.mSamples == kSampleCounts[0] };

            if ( !trial.mIsMeasured && !isFirst ) {
                continue;
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( isFirst ? GetName( trial.mDenoiser ).c_str() : "" );
            ImGui::TableNextColumn();

            if ( !trial.mIsMeasured ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "denoiser_table_unavailable" ).c_str() );
                continue;
            }

            ImGui::Text( "%u", trial.mSamples );
            ImGui::TableNextColumn();
            ImGui::Text( "%.4f", trial.mError );
            ImGui::TableNextColumn();
            ImGui::Text( "%.4f", trial.mFlicker );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( string::Format( "{:.2f} ms", trial.mMilliseconds ).c_str() );
        }

        ImGui::EndTable();
    }
}// namespace mikoto::editor
