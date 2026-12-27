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
//

#include <cmath>

#include <imgui.h>

#include <EASTL/array.h>
#include <EASTL/algorithm.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/sort.h>

#include <glm/glm.hpp>
#include <glm/gtx/common.hpp>
#include <glm/gtx/compatibility.hpp>

#include <implot.h>

#include <Filesystem/FileSystem.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/SystemStats.hh>
#include <Core/TimeService.hh>
#include <Text/LocalizationService.hh>

#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Passes/CrashTest.hh>
#include <Renderer/Core/RenderContext.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/IconsMaterialDesign.h>

#include <Panels/StatsPanel.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/RendererTools.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Components/AudioRuntime.hh>
#include <Scene/Components/DecalComponent.hh>
#include <Scene/Components/DestructibleComponent.hh>
#include <Scene/Components/ReflectionProbeComponent.hh>

#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ReflectionProbes/ReflectionProbeWorld.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    static auto Metrics( const char* id ) -> bool {
        if ( !ImGui::BeginTable( id, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "##Label", ImGuiTableColumnFlags_WidthStretch, 3.0f );
        ImGui::TableSetupColumn( "##Value", ImGuiTableColumnFlags_WidthStretch, 2.0f );
        return true;
    }

    MKT_NODISCARD static auto BeginMemoryTable( const char *id, int columns, float widthInEm, float rows ) -> bool {
        // Scroll an explicit minimum content width instead of squeezing a stretch
        // name column between fixed numeric columns in a narrow docked panel.
        // Keep names on one line so long categories never become vertical text.
        const float innerWidth{ ImGui::GetFontSize() * widthInEm + ImGui::GetStyle().CellPadding.x * 2.0f * columns };
        const ImGuiTableFlags flags{ ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
            ImGuiTableFlags_ScrollX | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit |
            ImGuiTableFlags_NoSavedSettings };

        if ( !ImGui::BeginTable( id, columns, flags, { 0.0f, ImGui::GetTextLineHeightWithSpacing() * rows }, innerWidth ) ) {
            return false;
        }

        ImGui::TableSetupScrollFreeze( 0, 1 );
        return true;
    }

    static auto SetupMemoryAxis( double maximumMiB, ImPlotCond condition ) -> void {
        // A compact plot has too little vertical room for ImPlot's default tick
        // density. Three major labels plus a font-scaled plot height leave clear
        // space between labels, including sub-MiB and multi-GiB ranges.
        constexpr double minimumRangeMiB{ 1.0 / 1024.0 };
        constexpr double peakHeadroom{ 1.1 };
        const double maximum{ std::max( minimumRangeMiB, maximumMiB * peakHeadroom ) };
        const double magnitude{ std::pow( 10.0, std::floor( std::log10( maximum ) ) ) };
        const double scaled{ maximum / magnitude };
        const double ceiling{ scaled <= 1.0 ? 1.0 : scaled <= 2.0 ? 2.0 : scaled <= 5.0 ? 5.0 : 10.0 };
        const double upperLimit{ ceiling * magnitude };
        const std::array<double, 3> ticks{ 0.0, upperLimit * 0.5, upperLimit };
        ImPlot::SetupAxisLimits( ImAxis_Y1, 0.0, upperLimit, condition );
        ImPlot::SetupAxisTicks( ImAxis_Y1, ticks.data(), static_cast<int>( ticks.size() ) );
        ImPlot::SetupAxisFormat( ImAxis_Y1, "%.3g" );
    }

    static auto MetricValue( const char* value ) -> void {
        const float width{ ImGui::CalcTextSize( value ).x };
        const float available{ ImGui::GetContentRegionAvail().x };
        if ( width <= available ) {
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + available - width );
            ImGui::TextUnformatted( value );
        }
        else {
            ImGui::TextWrapped( "%s", value );
        }
    }

    static auto Row( const char* label, const char* value, const char* tooltip = nullptr ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextWrapped( "%s", label );
        ImGui::TableNextColumn();
        MetricValue( value );

        if ( tooltip ) {
            imgui::widget::ItemTooltip( "%s", tooltip );
        }
    }

    static auto StreamingMemoryRow( const char* label, const char* cpu, const char* gpu, const char* tooltip ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextWrapped( "%s", label );
        imgui::widget::ItemTooltip( "%s", tooltip );

        ImGui::TableNextColumn();
        MetricValue( cpu );
        ImGui::TableNextColumn();
        MetricValue( gpu );
    }

    MKT_NODISCARD static auto Memory( core::f64 bytes ) -> eastl::string {
        constexpr core::f64 bytesPerMiB{ 1024.0 * 1024.0 };
        constexpr core::f64 bytesPerGiB{ bytesPerMiB * 1024.0 };
        return bytes >= bytesPerGiB ? string::Format( "{:.2f} GiB", bytes / bytesPerGiB ) :
            string::Format( "{:.1f} MiB", bytes / bytesPerMiB );
    }

    // Several types may share one queue.
    static auto CountPendingSubmissions( rhi::IGpuDevice& device ) -> core::usize {
        eastl::fixed_vector<const rhi::IQueue*, 3> queues{};
        core::usize count{};

        for ( const auto type: { rhi::QueueType::eGraphics, rhi::QueueType::eCompute, rhi::QueueType::eTransfer } ) {
            const auto* queue{ device.GetQueue( type ) };

            if ( queue && eastl::find( queues.begin(), queues.end(), queue ) == queues.end() ) {
                queues.push_back( queue );
                count += queue->GetPendingSubmissionCount();
            }
        }

        return count;
    }

    StatsPanel::StatsPanel( const StatsPanelCreateInfo& info )
        : Panel{ "Stats", "Panel", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_TABLE_CHART, mPanelName );
    }

    auto StatsPanel::CaptureFrameTimings() -> void {
        const auto *system{ RenderSystem::GetPtr() };

        if ( !system ) {
            return;
        }

        ( void )mCpuHistory.Push( core::as<core::f32>( system->GetCpuFrameMilliseconds() / 1000.0 ) );

        // The Scene view's share of the frame, matching the resolution and entities below.
        const auto view{ mState && mState->mEditorRenderer ? GetGraphInspection( *mState->mEditorRenderer ).GetGpuView() : renderer::GpuView::kNone };

        if ( view != mTimedView ) {
            mGpuHistory.Clear();
            mTimedView = view;
        }

        if ( const auto &profiler{ system->GetContext()->GetGpuProfiler() }; profiler.GetCaptureCount() != 0 && profiler.GetCapture().mFrame != mTimedFrame ) {
            mTimedFrame = profiler.GetCapture().mFrame;

            if ( const auto milliseconds{ profiler.GetViewMilliseconds( view ) }; milliseconds > 0.0 && mGpuHistory.Push( core::as<core::f32>( milliseconds / 1000.0 ) ) ) {
                mLastGpuSampleTime = core::TimeService::Get()->GetTime();
            }
        }

        // Never label a stopped or replaced view with an old bottleneck result.
        constexpr core::f64 kGpuSampleTimeoutSeconds{ 2.0 };

        if ( mGpuHistory.Count() && core::TimeService::Get()->GetTime() - mLastGpuSampleTime > kGpuSampleTimeoutSeconds ) {
            mGpuHistory.Clear();
        }

        mCpuFrames = mCpuHistory.Summarize();
        mGpuFrames = mGpuHistory.Summarize();
    }

    auto StatsPanel::Capture() -> void {
        MKT_BEGIN_PROFILER();
        mFrames = mHistory.Summarize();
        mSnapshot = {};

        if ( auto* assets{ asset::AssetRegistryService::GetPtr() }; assets && assets->IsInitialized() ) {
            const auto streaming{ assets->GetStreamingStatistics() };
            mSnapshot.streamingReservedCpu = double( streaming.mReserved.mCpuBytes );
            mSnapshot.streamingReservedGpu = double( streaming.mReserved.mGpuBytes );
            mSnapshot.streamingCpu = double( streaming.mResidentPayload.mCpuBytes );
            mSnapshot.streamingGpu = double( streaming.mResidentPayload.mGpuBytes );
            mSnapshot.streamingQueued = streaming.mQueued;
            mSnapshot.streamingLoading = streaming.mLoading;
            mSnapshot.streamingEvicted = streaming.mEvictedAssets;
            mSnapshot.streamingOverBudget = streaming.mOverBudget;
            mSnapshot.textureResidency = assets->GetResidencyStatistics();
        }

        const auto& shares{ RenderSystem::Get()->GetMemoryShares() };
        mSnapshot.rayClusterBytes = shares.GetHeld( MemoryUser::eRayClusters );
        mSnapshot.rayClusterLimit = shares.GetLimit( MemoryUser::eRayClusters );

        mSnapshot.cpu = core::SystemStats::Get()->GetCpuName();
        mSnapshot.cpuPercent = core::SystemStats::Get()->GetCpuUsage();
        mSnapshot.totalRam = core::SystemStats::Get()->GetTotalRam();
        mSnapshot.availableRam = core::SystemStats::Get()->GetFreeRam();
        mSnapshot.processRam = core::SystemStats::Get()->GetProcessRamUsage();
        mSnapshot.uptime = core::TimeService::Get()->GetTime();

        const auto* apiName{ GetGraphicsApiName( RenderSystem::Get()->GetActiveGraphicsApi() ) };
        mSnapshot.api = apiName ? apiName : MKT_LOC( "stats_unknown" ).c_str();

        if ( auto* device{ RenderSystem::Get()->GetGpuDevice() } ) {
            mSnapshot.gpu = device->GetDeviceName();
            mSnapshot.gpuHeapUsage = static_cast<double>( device->GetMemoryUsage() );
            mSnapshot.gpuSubmissions = CountPendingSubmissions( *device );
            mSnapshot.gpuObjectsWaiting = device->GetLifetimeStatistics().mWaitingObjects;

            if ( const auto* heap{ device->GetDescriptorHeap() } ) {
                const auto statistics{ heap->GetStatistics() };
                const auto textures{ static_cast<core::usize>( rhi::DescriptorKind::eTexture ) };
                mSnapshot.shaderTextures = statistics.mUsed[textures];
                mSnapshot.shaderTextureCapacity = statistics.mCapacity[textures];
            }

            const auto process{ device->GetProcessMemoryUsage() };
            mSnapshot.processGpuMemoryAvailable = process.mAvailable;
            mSnapshot.processVram = static_cast<double>( process.mLocalBytes );
            mSnapshot.processSharedGpuRam = static_cast<double>( process.mSharedBytes );
        }

        if ( mState && mState->mActiveScene ) {
            const auto& scene = *mState->mActiveScene;
            mSnapshot.scene = scene.GetName();
            mSnapshot.sceneState = scene.IsPlaying() ? MKT_LOC( "stats_playing" ).c_str() : scene.IsSimulating() ? MKT_LOC( "stats_simulating" ).c_str()
                                                                                                                 : MKT_LOC( "stats_editing" ).c_str();
            const auto& registry = scene.GetRegistry();
            mSnapshot.entities = scene.GetActors().size();
            mSnapshot.meshes = registry.view<scene::MeshComponent>().size();
            mSnapshot.lights = registry.view<scene::LightComponent>().size();
            mSnapshot.texts = registry.view<scene::TextComponent>().size();
            mSnapshot.decals = registry.view<scene::DecalComponent>().size();

            const auto *decalPool{ scene::FindDecalPool( scene ) };
            mSnapshot.spawnedDecals = decalPool ? decalPool->GetDecals().size() : 0;
            mSnapshot.reflectionProbes = 0;
            mSnapshot.savedReflectionProbes = 0;
            const auto *probeCubes{ scene.GetRenderState()->FindReflectionProbes() };

            for ( auto [entity, probe, tag]: registry.view<scene::ReflectionProbeComponent, scene::TagComponent>().each() ) {
                ++mSnapshot.reflectionProbes;

                if ( probe.mMode == scene::ReflectionProbeMode::eBaked && probeCubes &&
                     probeCubes->GetBakeState( static_cast<core::u64>( tag.GetGuid() ) ) == renderer::ReflectionProbeBakeState::eSaved ) {
                    ++mSnapshot.savedReflectionProbes;
                }
            }

            mSnapshot.rigidBodies = registry.view<scene::RigidBodyComponent>().size();
            mSnapshot.destructibles = registry.view<scene::DestructibleComponent>().size();
            mSnapshot.loosePieces = scene.GetPhysics() ? scene.GetPhysics()->GetLoosePieceCount() : 0;
            mSnapshot.colliders =
                registry.view<scene::BoxColliderComponent>().size() +
                registry.view<scene::SphereColliderComponent>().size() +
                registry.view<scene::CapsuleColliderComponent>().size() +
                registry.view<scene::MeshColliderComponent>().size();

            const auto sources = registry.view<scene::AudioSourceComponent>();
            mSnapshot.audioSources = sources.size();

            for ( auto [entity, voice]: registry.view<scene::AudioVoice>().each() ) {
                const auto source{ voice.GetSource() };

                if ( source && source->IsPlaying() ) {
                    ++mSnapshot.playingAudio;
                }
            }
        }

        if ( mState && mState->mEditorRenderer ) {
            auto& renderer = *mState->mEditorRenderer;
            const auto dimensions{ InferDimensions( renderer.GetRenderResolution() ) };
            const auto width{ dimensions.first };
            const auto height{ dimensions.second };
            mSnapshot.renderWidth = as<core::u32>( width );
            mSnapshot.renderHeight = as<core::u32>( height );
            mSnapshot.decalBinning = GetDiagnostics( renderer ).GetDecalDiagnostics();
            mSnapshot.lightGrid = GetDiagnostics( renderer ).GetLightGridStatistics();
            mSnapshot.surfaces = GetDiagnostics( renderer ).GetSurfaceStatistics();
        }

        CaptureAllocations();
        mCaptured = true;
    }

    auto StatsPanel::OnRender( float timeStep ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope allocations{ "Editor/Stats" };

        if ( !mPanelIsVisible ) {
            return;
        }

        if ( !mPaused ) {
            CaptureFrameTimings();
        }
        if ( !mPaused && mHistory.Push( timeStep ) ) {
            mElapsed += timeStep;

            if ( !mCaptured || mElapsed >= mIntervalUpdate ) {
                Capture();
                mElapsed = glm::fmod( mElapsed, mIntervalUpdate );
            }
        }

        ImGui::SetNextWindowSize( { 570, 700 }, ImGuiCond_FirstUseEver );

        if ( imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            mPanelIsFocused = ImGui::IsWindowFocused();
            mPanelIsHovered = ImGui::IsWindowHovered();

            if ( ImGui::Button( mPaused ? MKT_LOC( "stats_resume_capture" ).c_str() : MKT_LOC( "stats_pause_capture" ).c_str() ) ) {
                mPaused = !mPaused;
            }

            ImGui::SameLine();

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "stats_reset_history", "Reset history" ).c_str() ) ) {
                mHistory.Clear();
                mFrames = {};
                mCpuHistory.Clear();
                mGpuHistory.Clear();
                mCpuFrames = {};
                mGpuFrames = {};
                mElapsed = 0;
                mHeapHistoryWrite = 0;
                mHeapHistoryCount = 0;
                for ( core::usize kind{}; kind < memory::kAllocationKindCount; ++kind ) {
                    mHeapSampledPeaks[kind] = mMemorySnapshot.mHeap.mKinds[kind].mLiveBytes;
                }
            }

            ImGui::SameLine();

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "stats_copy_summary", "Copy summary" ).c_str() ) ) {
                const auto summary = string::Format( fmt::runtime( MKT_LOC( "stats_clipboard_summary" ).c_str() ),
                    mFrames.mFps, mFrames.mAverageMs, mFrames.mP95Ms, mFrames.mWorstMs, mSnapshot.cpuPercent, Memory( mSnapshot.processRam ),
                    mSnapshot.processGpuMemoryAvailable ? Memory( mSnapshot.processVram ) : eastl::string{ MKT_LOC( "stats_unavailable" ).c_str() }, mSnapshot.scene, mSnapshot.sceneState );

                ImGui::SetClipboardText( summary.c_str() );
            }

            constexpr core::f32 refreshWidth{ 160.0f };

            if ( ImGui::SliderFloat( InlineLabel( imgui::widget::LocalizedLabel( "stats_system_refresh", "System refresh" ), refreshWidth ).c_str(), &mIntervalUpdate, 0.1f, 2.0f, "%.1f s" ) ) {
                core::SystemStats::Get()->SetUpdateFrequency( mIntervalUpdate );
            }

            if ( mPaused ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "stats_capture_paused_values_and_history_are_frozen" ).c_str() );
            }

            if ( !mCaptured ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "stats_waiting_for_a_valid_frame_sample" ).c_str() );
            }

            DrawPerformance();
            DrawSystemInfo();
            DrawAllocations();
            DrawSceneInfo();
            DrawCrashTests();
        }

        ImGui::End();
    }

    auto StatsPanel::DrawPerformance() -> void {
        MKT_BEGIN_PROFILER();

        if ( !ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "stats_frame_timing", "Frame timing" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        if ( mFrames.mCount ) {
            ImGui::Text( "%.1f FPS", mFrames.mFps );
            ImGui::SameLine();
            ImGui::TextDisabled( MKT_LOC( "stats_ms_average_samples" ).c_str(), mFrames.mAverageMs, mFrames.mCount );
        }

        if ( Metrics( "FrameMetrics" ) ) {
            const auto unavailable{ MKT_LOC( "stats_unavailable" ) };
            Row( MKT_LOC( "stats_cpu_frame_time" ).c_str(), mCpuFrames.mCount ? string::Format( "{:.2f} ms", mCpuFrames.mAverageMs ).c_str() : unavailable.c_str(),
                MKT_LOC( "stats_cpu_frame_time_help" ).c_str() );
            Row( MKT_LOC( "stats_gpu_frame_time" ).c_str(), mGpuFrames.mCount ? string::Format( "{:.2f} ms", mGpuFrames.mAverageMs ).c_str() : unavailable.c_str(),
                MKT_LOC( "stats_gpu_frame_time_help" ).c_str() );

            if ( const auto* context{ renderer::RenderSystem::Get()->GetContext() }; context && context->GetPresentMilliseconds() > 0.0 ) {
                Row( MKT_LOC( "stats_present_time" ).c_str(), string::Format( "{:.3f} ms", context->GetPresentMilliseconds() ).c_str(),
                    MKT_LOC( "stats_present_time_help" ).c_str() );
            }

            if ( const auto interfaceTime{ imgui::ImGuiService::Get()->GetGpuMilliseconds() }; interfaceTime > 0.0 ) {
                Row( MKT_LOC( "stats_interface_time" ).c_str(), string::Format( "{:.3f} ms", interfaceTime ).c_str(), MKT_LOC( "stats_interface_time_help" ).c_str() );
            }

            auto bottleneck{ unavailable };
            if ( mCpuFrames.mCount && mGpuFrames.mCount ) {
                // A small dead band avoids toggling CPU/GPU labels on normal jitter.
                constexpr core::f64 kBottleneckRatio{ 1.1 };
                bottleneck = mGpuFrames.mAverageMs > mCpuFrames.mAverageMs * kBottleneckRatio ? MKT_LOC( "stats_gpu_bound" ).c_str() :
                    mCpuFrames.mAverageMs > mGpuFrames.mAverageMs * kBottleneckRatio ? MKT_LOC( "stats_cpu_bound" ).c_str() : MKT_LOC( "stats_balanced" ).c_str();
            }
            Row( MKT_LOC( "stats_frame_bound_by" ).c_str(), bottleneck.c_str(), MKT_LOC( "stats_frame_bound_help" ).c_str() );
            Row( MKT_LOC( "stats_median" ).c_str(), string::Format( "{:.2f} ms", mFrames.mMedianMs ).c_str() );
            Row( MKT_LOC( "stats_95th_percentile" ).c_str(), string::Format( "{:.2f} ms", mFrames.mP95Ms ).c_str() );
            Row( MKT_LOC( "stats_worst_frame" ).c_str(), string::Format( "{:.2f} ms", mFrames.mWorstMs ).c_str() );
            ImGui::EndTable();
        }

        constexpr eastl::array rates{ 30, 60, 120, 144, 165, 180, 210, 240, 260 };
        constexpr core::f32 millisecondsPerSecond{ 1000.0f };
        constexpr core::f32 budgetPickerWidth{ 140.0f };
        const auto currentBudget{ string::Format( "{} FPS", rates[mTargetIndex] ) };

        if ( ImGui::BeginCombo( InlineLabel( imgui::widget::LocalizedLabel( "stats_frame_budget", "Frame budget" ), budgetPickerWidth ).c_str(), currentBudget.c_str() ) ) {
            for ( core::i32 index{}; index < core::as<core::i32>( rates.size() ); ++index ) {
                const auto label{ string::Format( "{} FPS", rates[index] ) };
                const bool selected{ mTargetIndex == index };

                if ( ImGui::Selectable( label.c_str(), selected ) ) {
                    mTargetIndex = index;
                    core::TimeService::Get()->SetFrameBudget( 1000.0 / rates[index] );
                }

                if ( selected ) {
                    ImGui::SetItemDefaultFocus();
                }
            }

            ImGui::EndCombo();
        }

        const core::f32 budget{ millisecondsPerSecond / core::as<core::f32>( rates[mTargetIndex] ) };
        float plotMaximum{ budget * 2 };

        for ( usize i{}; i < mHistory.Count(); ++i ) {
            plotMaximum = eastl::max( plotMaximum, mHistory.At( i ) );
        }

        if ( ImPlot::BeginPlot( "##FrameHistory", { -1, 180 }, ImPlotFlags_Crosshairs ) ) {
            ImPlot::SetupAxes( MKT_LOC( "stats_frame_oldest_to_newest" ).c_str(), MKT_LOC( "stats_time_ms" ).c_str() );
            const auto limits{ mPaused ? ImPlotCond_Once : ImPlotCond_Always };
            ImPlot::SetupAxesLimits( 0, eastl::max( 1.0, double( mHistory.Count() ) - 1.0 ),
                0, plotMaximum * 1.1, limits );
            ImPlot::SetupAxisFormat( ImAxis_Y1, "%.1f" );
            ImPlotSpec line{};
            line.LineWeight = 1.5f;
            line.FillAlpha = 0.15f;
            line.Flags = ImPlotLineFlags_Shaded;
            ImPlot::PlotLineG( MKT_LOC( "stats_frame_time" ).c_str(), []( int index, void* data ) {
                return ImPlotPoint{ double( index ), static_cast<FrameHistory*>( data )->At( size_t( index ) ) };
            }, &mHistory, static_cast<int>( mHistory.Count() ), line );
            ImPlotSpec reference{};
            reference.LineColor = ImGui::GetStyleColorVec4( ImGuiCol_PlotHistogram );
            reference.Flags = ImPlotInfLinesFlags_Horizontal;
            const auto label{ string::Format( "Budget ({:.2f} ms)", budget ) };
            ImPlot::PlotInfLines( label.c_str(), &budget, 1, reference );
            ImPlot::EndPlot();
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "stats_pause_capture_to_zoom_and_pan_the_history" ).c_str() );
        ImGui::TextDisabled( MKT_LOC( "stats_rolling_window_up_to_frames_fps_frames_elapsed_time" ).c_str(), FrameHistory::kCapacity );
    }

    auto StatsPanel::DrawSystemInfo() -> void {
        MKT_BEGIN_PROFILER();

        if ( !ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "stats_system_and_memory", "System and memory" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        const auto unavailable{ MKT_LOC( "stats_unavailable" ) };
        const auto cpuLabel{ MKT_LOC( "stats_cpu" ) };
        const auto gpuLabel{ MKT_LOC( "stats_gpu" ) };

        if ( ImGui::BeginTable( "SystemHardware", 2, ImGuiTableFlags_NoSavedSettings ) ) {
            const float labelWidth{ eastl::max( ImGui::CalcTextSize( cpuLabel.c_str() ).x, ImGui::CalcTextSize( gpuLabel.c_str() ).x ) };
            ImGui::TableSetupColumn( "##Hardware", ImGuiTableColumnFlags_WidthFixed, labelWidth );
            ImGui::TableSetupColumn( "##Model", ImGuiTableColumnFlags_WidthStretch );

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled( "%s", cpuLabel.c_str() );
            ImGui::TableNextColumn();
            ImGui::TextWrapped( "%s", mSnapshot.cpu.empty() ? unavailable.c_str() : mSnapshot.cpu.c_str() );

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled( "%s", gpuLabel.c_str() );
            ImGui::TableNextColumn();
            ImGui::TextWrapped( "%s", mSnapshot.gpu.empty() ? unavailable.c_str() : mSnapshot.gpu.c_str() );
            ImGui::EndTable();
        }

        if ( Metrics( "SystemActivity" ) ) {
            Row( MKT_LOC( "stats_cpu_usage_whole_system" ).c_str(), string::Format( "{:.1f}%", mSnapshot.cpuPercent ).c_str() );
            Row( MKT_LOC( "stats_graphics_api" ).c_str(), mSnapshot.api.c_str() );
            Row( MKT_LOC( "stats_uptime" ).c_str(), core::TimeService::Get()->ToString( mSnapshot.uptime ).c_str() );
            ImGui::EndTable();
        }

        ImGui::SeparatorText( MKT_LOC( "stats_memory_heading" ).c_str() );
        if ( mSnapshot.totalRam > 0 ) {
            const float used{ core::as<core::f32>( eastl::clamp( 1.0 - mSnapshot.availableRam / mSnapshot.totalRam, 0.0, 1.0 ) ) };
            const auto percentage{ string::Format( "{:.1f}%", used * 100.0f ) };
            ImGui::TextUnformatted( MKT_LOC( "stats_system_ram_usage" ).c_str() );
            ImGui::ProgressBar( used, { -1.0f, ImGui::GetTextLineHeightWithSpacing() }, percentage.c_str() );
        }

        if ( Metrics( "SystemMemory" ) ) {
            Row( MKT_LOC( "stats_process_ram_resident" ).c_str(), Memory( mSnapshot.processRam ).c_str() );
            Row( MKT_LOC( "stats_available_system_ram" ).c_str(), mSnapshot.totalRam > 0 ? Memory( mSnapshot.availableRam ).c_str() : unavailable.c_str() );
            Row( MKT_LOC( "stats_total_system_ram" ).c_str(), mSnapshot.totalRam > 0 ? Memory( mSnapshot.totalRam ).c_str() : unavailable.c_str() );
            Row( MKT_LOC( "stats_process_vram_local" ).c_str(), mSnapshot.processGpuMemoryAvailable ? Memory( mSnapshot.processVram ).c_str() : unavailable.c_str() );
            Row( MKT_LOC( "stats_process_gpu_shared_ram" ).c_str(), mSnapshot.processGpuMemoryAvailable ? Memory( mSnapshot.processSharedGpuRam ).c_str() : unavailable.c_str() );
            Row( MKT_LOC( "stats_gpu_usage_backend_estimate" ).c_str(), mSnapshot.gpu.empty() ? unavailable.c_str() : Memory( mSnapshot.gpuHeapUsage ).c_str(),
                MKT_LOC( "stats_backend_dependent_heap_accounting_this_is_not_the_process_vram" ).c_str() );
            Row( MKT_LOC( "stats_gpu_submissions" ).c_str(), string::Format( "{}", mSnapshot.gpuSubmissions ).c_str(), MKT_LOC( "stats_gpu_submissions_help" ).c_str() );
            Row( MKT_LOC( "stats_gpu_objects_waiting" ).c_str(), string::Format( "{}", mSnapshot.gpuObjectsWaiting ).c_str(), MKT_LOC( "stats_gpu_objects_waiting_help" ).c_str() );

            if ( mSnapshot.shaderTextureCapacity ) {
                Row( MKT_LOC( "stats_gpu_descriptors" ).c_str(), string::Format( "{} / {}", mSnapshot.shaderTextures, mSnapshot.shaderTextureCapacity ).c_str(), MKT_LOC( "stats_gpu_descriptors_help" ).c_str() );
            }
            ImGui::EndTable();
        }

        ImGui::SeparatorText( MKT_LOC( "stats_asset_streaming_heading" ).c_str() );
        if ( Metrics( "StreamingActivity" ) ) {
            Row( MKT_LOC( "stats_streaming_jobs_queued_loading" ).c_str(), string::Format( "{} / {}", mSnapshot.streamingQueued, mSnapshot.streamingLoading ).c_str() );
            Row( MKT_LOC( "stats_streaming_payload_budget" ).c_str(),
                MKT_LOC( mSnapshot.streamingOverBudget ? "stats_streaming_over_budget" : "stats_within_budget" ).c_str(),
                mSnapshot.streamingOverBudget ? MKT_LOC( "stats_exceeded_referenced_assets_remain_resident" ).c_str() : nullptr );

            if ( const auto& textures{ mSnapshot.textureResidency }; textures.mTextures > 0 ) {
                Row( MKT_LOC( "stats_streamed_textures" ).c_str(),
                    string::Format( fmt::runtime( MKT_LOC( "stats_streamed_textures_value" ).c_str() ), Memory( double( textures.mTextureBytes ) ),
                        Memory( double( textures.mTextureBudgetBytes ) ), textures.mWaiting ).c_str(),
                    MKT_LOC( "stats_streamed_textures_help" ).c_str() );
                Row( MKT_LOC( "stats_streamed_textures_wanted" ).c_str(), Memory( double( textures.mWantedBytes ) ).c_str(),
                    MKT_LOC( "stats_streamed_textures_wanted_help" ).c_str() );
                Row( MKT_LOC( "stats_largest_texture" ).c_str(), string::Format( "{}", textures.mLargestSize ).c_str(), MKT_LOC( "stats_largest_texture_help" ).c_str() );
            }

            if ( mSnapshot.rayClusterBytes > 0 ) {
                Row( MKT_LOC( "stats_ray_clusters" ).c_str(),
                    string::Format( fmt::runtime( MKT_LOC( "stats_ray_clusters_value" ).c_str() ), Memory( double( mSnapshot.rayClusterBytes ) ),
                        Memory( double( mSnapshot.rayClusterLimit ) ) ).c_str(),
                    MKT_LOC( "stats_ray_clusters_help" ).c_str() );
            }

            Row( MKT_LOC( "stats_assets_evicted_from_cache" ).c_str(), string::Format( "{}", mSnapshot.streamingEvicted ).c_str() );
            ImGui::EndTable();
        }

        if ( ImGui::BeginTable( "StreamingMemory", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings ) ) {
            ImGui::TableSetupColumn( "##Label", ImGuiTableColumnFlags_WidthStretch, 2.0f );
            ImGui::TableSetupColumn( "##Cpu", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "##Gpu", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableNextRow( ImGuiTableRowFlags_Headers );
            ImGui::TableSetColumnIndex( 1 );
            MetricValue( cpuLabel.c_str() );
            ImGui::TableNextColumn();
            MetricValue( gpuLabel.c_str() );

            StreamingMemoryRow( MKT_LOC( "stats_streaming_resident_payload" ).c_str(), Memory( mSnapshot.streamingCpu ).c_str(),
                Memory( mSnapshot.streamingGpu ).c_str(), MKT_LOC( "stats_logical_cached_model_and_texture_payloads_not_process_residency_excludes" ).c_str() );
            StreamingMemoryRow( MKT_LOC( "stats_streaming_import_reservations" ).c_str(), Memory( mSnapshot.streamingReservedCpu ).c_str(),
                Memory( mSnapshot.streamingReservedGpu ).c_str(), MKT_LOC( "stats_estimated_admission_reservations_not_measured_staging_or_driver_allocation_an" ).c_str() );
            ImGui::EndTable();
        }
    }

    MKT_NODISCARD static auto AllocationMemory( core::u64 bytes ) -> eastl::string {
        if ( bytes < 1024 ) {
            return string::Format( "{} B", bytes );
        }
        if ( bytes < 1024 * 1024 ) {
            return string::Format( "{:.1f} KiB", double( bytes ) / 1024.0 );
        }
        return Memory( double( bytes ) );
    }

    auto StatsPanel::CaptureAllocations() -> void {
        // Read after the other statistics so snapshot formatting does not make
        // its own temporary strings look like persistent allocations. Sampling
        // is throttled with the existing Stats refresh and pause controls.
        constexpr double bytesPerMiB{ 1024.0 * 1024.0 };
        const memory::AllocationScope uiAllocations{ "Editor/MemoryProfiler" };
        memory::MemoryProfiler::GetSnapshot( mMemorySnapshot );
        mMemoryCaptureStatistics = memory::MemoryProfiler::GetCaptureStatistics();
        if ( mMemoryCaptureStatistics.mStartedNs != 0 ) {
            mMemoryScopes.resize( memory::kMemoryScopeCapacity );
            mMemoryScopes.resize( memory::MemoryProfiler::GetScopes( { mMemoryScopes.data(), mMemoryScopes.size() } ) );
            mMemorySamples.resize( memory::kMemorySampleCapacity );
            mMemorySamples.resize( memory::MemoryProfiler::GetSamples( { mMemorySamples.data(), mMemorySamples.size() } ) );
        }
        else {
            mMemoryScopes.clear();
            mMemorySamples.clear();
        }
        const double elapsed{ mSnapshot.uptime - mHeapCapturedAt };
        for ( core::usize kind{}; kind < memory::kAllocationKindCount; ++kind ) {
            const auto& counters{ mMemorySnapshot.mHeap.mKinds[kind] };
            if ( mHeapCapturedAt > 0 && elapsed > 0 ) {
                mHeapAllocationRates[kind] = double( counters.mAllocations - mHeapPreviousAllocations[kind] ) / elapsed;
                mHeapByteRates[kind] = double( counters.mAllocatedBytes - mHeapPreviousBytes[kind] ) / elapsed;
            }
            mHeapPreviousAllocations[kind] = counters.mAllocations;
            mHeapPreviousBytes[kind] = counters.mAllocatedBytes;
            mHeapSampledPeaks[kind] = eastl::max( mHeapSampledPeaks[kind], counters.mLiveBytes );
            mHeapHistory[kind][mHeapHistoryWrite] = float( double( counters.mLiveBytes ) / bytesPerMiB );
        }
        mHeapCapturedAt = mSnapshot.uptime;
        mHeapHistoryWrite = ( mHeapHistoryWrite + 1 ) % FrameHistory::kCapacity;
        mHeapHistoryCount = eastl::min( mHeapHistoryCount + 1, core::usize{ FrameHistory::kCapacity } );
    }

    static auto SignedMemory( core::i64 bytes ) -> eastl::string {
        return string::Format( "{:+.3f} MiB", double( bytes ) / ( 1024.0 * 1024.0 ) );
    }

    static auto MemoryControlSameLine( const char *label ) -> void {
        const auto &style{ ImGui::GetStyle() };
        const float width{ ImGui::CalcTextSize( label ).x + style.FramePadding.x * 2.0f };
        const float used{ eastl::max( 0.0f, ImGui::GetItemRectMax().x - ImGui::GetCursorScreenPos().x ) };
        if ( ImGui::GetContentRegionAvail().x - used >= width + style.ItemSpacing.x ) {
            ImGui::SameLine();
        }
    }

    auto StatsPanel::DrawMemoryProfiler() -> void {
        const memory::AllocationScope uiAllocations{ "Editor/MemoryProfiler" };
        auto &profiler{ mMemoryCaptureStatistics };
        if ( ImGui::Button( MKT_LOC( profiler.mCapturing ? "memory_stop_capture" : "memory_start_capture" ).c_str() ) ) {
            if ( profiler.mCapturing ) {
                memory::MemoryProfiler::StopCapture();
                mMemoryError = false;
            }
            else {
                mMemoryError = !memory::MemoryProfiler::StartCapture( "Editor capture" );
                mMemorySamples.clear();
                mMemoryScopes.clear();
                mMemoryLiveOffset = 0;
            }
            profiler = memory::MemoryProfiler::GetCaptureStatistics();
        }
        MemoryControlSameLine( MKT_LOC( "memory_clear_capture" ).c_str() );
        ImGui::BeginDisabled( profiler.mCapturing );
        if ( ImGui::Button( MKT_LOC( "memory_clear_capture" ).c_str() ) ) {
            ( void )memory::MemoryProfiler::ClearCapture();
            profiler = memory::MemoryProfiler::GetCaptureStatistics();
            mMemoryLiveOffset = 0;
            mMemorySamples.clear();
            mMemoryScopes.clear();
        }
        ImGui::EndDisabled();
        MemoryControlSameLine( MKT_LOC( "memory_export_capture" ).c_str() );
        ImGui::BeginDisabled( profiler.mCapturing || profiler.mStartedNs == 0 );
        if ( ImGui::Button( MKT_LOC( "memory_export_capture" ).c_str() ) ) {
            const auto path{ filesystem::SaveFileDialog( "MemoryCapture.json", { { "JSON", "json" } } ) };
            if ( !path.IsEmpty() ) {
                mMemoryError = !memory::MemoryProfiler::ExportCaptureJSON( path.GetPathTyped<std::filesystem::path>() );
            }
        }
        ImGui::EndDisabled();
        if ( mMemoryError ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "memory_operation_failed" ).c_str() );
        }

        if ( Metrics( "MemoryProcess" ) ) {
            const auto unavailable{ MKT_LOC( "stats_unavailable" ) };
            Row( MKT_LOC( "memory_private_commit" ).c_str(), mMemorySnapshot.mProcess.mAvailable ? AllocationMemory( mMemorySnapshot.mProcess.mPrivateBytes ).c_str() : unavailable.c_str() );
            Row( MKT_LOC( "memory_resident" ).c_str(), mMemorySnapshot.mProcess.mAvailable ? AllocationMemory( mMemorySnapshot.mProcess.mResidentBytes ).c_str() : unavailable.c_str() );
            Row( MKT_LOC( "memory_capture_storage" ).c_str(), AllocationMemory( profiler.mStorageBytes ).c_str() );
            Row( MKT_LOC( "memory_capture_live" ).c_str(), string::Format( "{} / {}", profiler.mLiveAllocations, AllocationMemory( profiler.mLiveBytes ) ).c_str() );
            Row( MKT_LOC( "memory_overwritten" ).c_str(), string::Format( "{} / {}", profiler.mOverwrittenEvents, profiler.mOverwrittenScopes ).c_str(),
                MKT_LOC( "memory_capture_limits_help" ).c_str() );
            Row( MKT_LOC( "memory_live_overflow" ).c_str(), string::Format( "{} / {} / {}", profiler.mLiveTrackingOverflow, profiler.mUnmatchedFrees, profiler.mIncompleteScopes ).c_str(),
                MKT_LOC( "memory_capture_limits_help" ).c_str() );
            ImGui::EndTable();
        }

        if ( ImGui::Button( MKT_LOC( "memory_snapshot_a" ).c_str() ) ) {
            memory::MemoryProfiler::GetSnapshot( mMemoryBaseline );
            mMemoryHasBaseline = true;
            mMemoryHasComparison = false;
        }
        MemoryControlSameLine( MKT_LOC( "memory_snapshot_b" ).c_str() );
        ImGui::BeginDisabled( !mMemoryHasBaseline );
        if ( ImGui::Button( MKT_LOC( "memory_snapshot_b" ).c_str() ) ) {
            memory::MemoryProfiler::GetSnapshot( mMemoryComparison );
            mMemoryHasComparison = true;
        }
        ImGui::EndDisabled();
        MemoryControlSameLine( MKT_LOC( "memory_export_snapshot" ).c_str() );
        if ( ImGui::Button( MKT_LOC( "memory_export_snapshot" ).c_str() ) ) {
            const auto path{ filesystem::SaveFileDialog( "MemorySnapshot.csv", { { "CSV", "csv" } } ) };
            if ( !path.IsEmpty() ) {
                mMemoryError = !memory::MemoryProfiler::ExportSnapshotCSV( path.GetPathTyped<std::filesystem::path>(),
                    mMemoryHasComparison ? mMemoryComparison : mMemorySnapshot );
            }
        }
        if ( mMemoryHasBaseline ) {
            const auto difference{ memory::MemoryProfiler::GetDifference( mMemoryBaseline,
                mMemoryHasComparison ? mMemoryComparison : mMemorySnapshot ) };
            const auto &kind{ difference.mKinds[static_cast<core::usize>( mHeapKind )] };
            if ( Metrics( "MemoryComparison" ) ) {
                Row( MKT_LOC( "memory_private_delta" ).c_str(), difference.mProcessAvailable ? SignedMemory( difference.mPrivateBytes ).c_str() : "-" );
                Row( MKT_LOC( "memory_retained_delta" ).c_str(), SignedMemory( kind.mLiveBytes ).c_str() );
                Row( MKT_LOC( "memory_allocated_freed" ).c_str(), string::Format( "{} / {}", SignedMemory( kind.mAllocatedBytes ), SignedMemory( kind.mFreedBytes ) ).c_str() );
                ImGui::EndTable();
            }
        }

        if ( mMemorySamples.size() > 1 && ImPlot::BeginPlot( "##MemoryCaptureTimeline", { -1.0f, ImGui::GetTextLineHeightWithSpacing() * 11.0f }, ImPlotFlags_NoMenus ) ) {
            constexpr double nanosecondsPerSecond{ 1000000000.0 };
            constexpr double bytesPerMiB{ 1024.0 * 1024.0 };
            double maximumMiB{};
            for ( core::usize index{}; index < mMemorySamples.size(); ++index ) {
                mMemorySampleTimes[index] = double( mMemorySamples[index].mTimestampNs - profiler.mStartedNs ) / nanosecondsPerSecond;
                mMemorySamplePrivate[index] = double( mMemorySamples[index].mPrivateBytes ) / bytesPerMiB;
                mMemorySampleTracked[index] = double( mMemorySamples[index].mTrackedBytes ) / bytesPerMiB;
                maximumMiB = std::max( maximumMiB, mMemorySampleTracked[index] );
                if ( mMemorySamples[index].mProcessAvailable ) {
                    maximumMiB = std::max( maximumMiB, mMemorySamplePrivate[index] );
                }
            }
            ImPlot::SetupAxes( MKT_LOC( "memory_capture_seconds" ).c_str(), "MiB", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_None );
            SetupMemoryAxis( maximumMiB, ImPlotCond_Always );
            if ( mMemorySamples.back().mProcessAvailable ) {
                ImPlot::PlotLine( MKT_LOC( "memory_private_commit" ).c_str(), mMemorySampleTimes.data(), mMemorySamplePrivate.data(), core::as<int>( mMemorySamples.size() ) );
            }
            ImPlot::PlotLine( MKT_LOC( "memory_tracked" ).c_str(), mMemorySampleTimes.data(), mMemorySampleTracked.data(), core::as<int>( mMemorySamples.size() ) );
            ImPlot::EndPlot();
        }

        const auto tagName{ [this]( core::u32 tag ) -> core::cstr {
            return tag < mMemorySnapshot.mHeap.mCategoryCount ? mMemorySnapshot.mHeap.mCategories[tag].mName.data() : "?";
        } };
        if ( ImGui::TreeNode( MKT_LOC( "memory_live_allocations" ).c_str() ) ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "memory_capture_coverage" ).c_str() );
            memory::MemoryAllocationQuery query{
                .mOffset = mMemoryLiveOffset,
                .mKind = static_cast<memory::AllocationKind>( mHeapKind ),
                .mFilterKind = true,
            };
            mMemoryLive.resize( kMemoryUiPageSize );
            auto result{ memory::MemoryProfiler::GetLiveAllocations( { mMemoryLive.data(), mMemoryLive.size() }, query ) };
            if ( mMemoryLiveOffset != 0 && mMemoryLiveOffset >= result.mTotal ) {
                mMemoryLiveOffset = 0;
                query.mOffset = 0;
                result = memory::MemoryProfiler::GetLiveAllocations( { mMemoryLive.data(), mMemoryLive.size() }, query );
            }
            mMemoryLive.resize( result.mWritten );
            ImGui::BeginDisabled( mMemoryLiveOffset == 0 );
            if ( ImGui::Button( MKT_LOC( "memory_previous" ).c_str() ) ) {
                mMemoryLiveOffset -= eastl::min( mMemoryLiveOffset, kMemoryUiPageSize );
            }
            ImGui::EndDisabled();
            MemoryControlSameLine( MKT_LOC( "memory_next" ).c_str() );
            ImGui::BeginDisabled( mMemoryLiveOffset + result.mWritten >= result.mTotal );
            if ( ImGui::Button( MKT_LOC( "memory_next" ).c_str() ) ) {
                mMemoryLiveOffset += kMemoryUiPageSize;
            }
            ImGui::EndDisabled();
            ImGui::Text( "%zu / %zu", result.mWritten, result.mTotal );
            if ( BeginMemoryTable( "MemoryLive", 4, 54.0f, 9.0f ) ) {
                ImGui::TableSetupColumn( MKT_LOC( "memory_address" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 12.0f );
                ImGui::TableSetupColumn( MKT_LOC( "stats_allocations_live_bytes" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.0f );
                ImGui::TableSetupColumn( MKT_LOC( "stats_allocations_category" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 24.0f );
                ImGui::TableSetupColumn( MKT_LOC( "memory_thread" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10.0f );
                ImGui::TableHeadersRow();
                for ( const auto &allocation: mMemoryLive ) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::Text( "0x%llx", allocation.mAddress );
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( AllocationMemory( allocation.mRequestedBytes ).c_str() );
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( tagName( allocation.mCategory ) );
                    imgui::widget::ItemTooltip( "%s", tagName( allocation.mCategory ) );
                    ImGui::TableNextColumn();
                    ImGui::Text( "%llu", allocation.mThread );
                }
                ImGui::EndTable();
            }
            ImGui::TreePop();
        }

        if ( ImGui::TreeNode( MKT_LOC( "memory_allocation_history" ).c_str() ) ) {
            mMemoryEvents.resize( kMemoryUiPageSize );
            mMemoryEvents.resize( memory::MemoryProfiler::GetAllocationEvents( { mMemoryEvents.data(), mMemoryEvents.size() } ) );
            if ( BeginMemoryTable( "MemoryEvents", 4, 40.0f, 9.0f ) ) {
                ImGui::TableSetupColumn( MKT_LOC( "memory_operation" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10.0f );
                ImGui::TableSetupColumn( MKT_LOC( "memory_address" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 12.0f );
                ImGui::TableSetupColumn( MKT_LOC( "stats_allocations_live_bytes" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.0f );
                ImGui::TableSetupColumn( MKT_LOC( "memory_thread" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10.0f );
                ImGui::TableHeadersRow();
                for ( const auto &event: mMemoryEvents ) {
                    if ( event.mAllocation.mKind != static_cast<memory::AllocationKind>( mHeapKind ) ) {
                        continue;
                    }
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( MKT_LOC( event.mOperation == memory::MemoryAllocationOperation::eAllocate ? "memory_allocate" : "memory_free" ).c_str() );
                    ImGui::TableNextColumn();
                    ImGui::Text( "0x%llx", event.mAllocation.mAddress );
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( AllocationMemory( event.mAllocation.mRequestedBytes ).c_str() );
                    ImGui::TableNextColumn();
                    ImGui::Text( "%llu", event.mThread );
                }
                ImGui::EndTable();
            }
            ImGui::TreePop();
        }

        if ( ImGui::TreeNode( MKT_LOC( "memory_scopes" ).c_str() ) ) {
            imgui::widget::SearchFilter( "##MemoryScopeFilter", mMemoryScopeFilter, MKT_LOC( "stats_allocations_search" ), -1.0f );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "memory_scopes_help" ).c_str() );
            if ( BeginMemoryTable( "MemoryScopes", 5, 72.0f, 10.0f ) ) {
                ImGui::TableSetupColumn( MKT_LOC( "memory_scope" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 36.0f );
                ImGui::TableSetupColumn( MKT_LOC( "memory_allocated" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.0f );
                ImGui::TableSetupColumn( MKT_LOC( "memory_freed" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.0f );
                ImGui::TableSetupColumn( MKT_LOC( "memory_private_delta" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10.0f );
                ImGui::TableSetupColumn( MKT_LOC( "memory_duration" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10.0f );
                ImGui::TableHeadersRow();
                for ( const auto &scope: mMemoryScopes ) {
                    if ( !mMemoryScopeFilter.PassFilter( scope.mName.data() ) ) {
                        continue;
                    }
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( scope.mName.data() );
                    imgui::widget::ItemTooltip( "%s\n%s | %llu", scope.mName.data(), scope.mPhase.data(), scope.mThread );
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( AllocationMemory( scope.mThreadAllocatedBytes ).c_str() );
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( AllocationMemory( scope.mThreadFreedBytes ).c_str() );
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( scope.mProcessSampled ? SignedMemory( scope.mPrivateBytes ).c_str() : "-" );
                    ImGui::TableNextColumn();
                    ImGui::Text( "%.3f ms", double( scope.mDurationNs ) / 1000000.0 );
                }
                ImGui::EndTable();
            }
            ImGui::TreePop();
        }
    }


    auto StatsPanel::DrawAllocations() -> void {
        if ( !ImGui::CollapsingHeader( MKT_LOC( "stats_allocations_heading" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }
        ImGui::TextWrapped( "%s", MKT_LOC( "stats_allocations_scope" ).c_str() );
        const char* kinds[]{ "EASTL", MKT_LOC( "stats_allocations_arrays" ).c_str() };
        if ( Metrics( "HeapKind" ) ) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( MKT_LOC( "stats_allocations_source" ).c_str() );
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -1.0f );
            if ( ImGui::Combo( "##HeapKind", &mHeapKind, kinds, IM_ARRAYSIZE( kinds ) ) ) {
                mMemoryLiveOffset = 0;
            }
            ImGui::EndTable();
        }
        DrawMemoryProfiler();
        const auto kind{ static_cast<core::usize>( mHeapKind ) };
        const auto& counters{ mMemorySnapshot.mHeap.mKinds[kind] };
        if ( Metrics( "HeapCounters" ) ) {
            Row( MKT_LOC( "stats_allocations_live_bytes" ).c_str(), AllocationMemory( counters.mLiveBytes ).c_str() );
            Row( MKT_LOC( "stats_allocations_backing" ).c_str(), AllocationMemory( counters.mLiveBackingBytes ).c_str(),
                MKT_LOC( "stats_allocations_backing_help" ).c_str() );
            Row( MKT_LOC( "stats_allocations_overhead" ).c_str(), AllocationMemory( counters.mLiveBackingBytes - counters.mLiveBytes ).c_str() );
            Row( MKT_LOC( "stats_allocations_live_blocks" ).c_str(), string::Format( "{}", counters.mLiveAllocations ).c_str() );
            Row( MKT_LOC( "stats_allocations_sampled_peak" ).c_str(), AllocationMemory( mHeapSampledPeaks[kind] ).c_str(),
                MKT_LOC( "stats_allocations_peak_help" ).c_str() );
            Row( MKT_LOC( "stats_allocations_rate" ).c_str(), string::Format( "{:.0f}/s", mHeapAllocationRates[kind] ).c_str() );
            Row( MKT_LOC( "stats_allocations_byte_rate" ).c_str(), string::Format( "{}/s", AllocationMemory( core::as<core::u64>( mHeapByteRates[kind] ) ) ).c_str() );
            Row( MKT_LOC( "stats_allocations_total" ).c_str(), string::Format( "{} / {}", counters.mAllocations, counters.mFrees ).c_str() );
            Row( MKT_LOC( "stats_allocations_volume" ).c_str(), string::Format( "{} / {}", AllocationMemory( counters.mAllocatedBytes ), AllocationMemory( counters.mFreedBytes ) ).c_str() );
            Row( MKT_LOC( "stats_allocations_failures" ).c_str(), string::Format( "{}", counters.mFailures ).c_str() );
            ImGui::EndTable();
        }

        if ( mHeapHistoryCount > 0 && ImPlot::BeginPlot( "##HeapHistory", { -1.0f, ImGui::GetTextLineHeightWithSpacing() * 9.0f }, ImPlotFlags_NoLegend | ImPlotFlags_NoMenus ) ) {
            ImPlot::SetupAxes( MKT_LOC( "stats_allocations_samples" ).c_str(), "MiB",
                ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_None );
            constexpr double bytesPerMiB{ 1024.0 * 1024.0 };
            SetupMemoryAxis( double( mHeapSampledPeaks[kind] ) / bytesPerMiB, mPaused ? ImPlotCond_Once : ImPlotCond_Always );
            const int offset{ mHeapHistoryCount == FrameHistory::kCapacity ? static_cast<int>( mHeapHistoryWrite ) : 0 };
            ImPlotSpec line{};
            line.Offset = offset;
            ImPlot::PlotLine( kinds[kind], mHeapHistory[kind].data(), static_cast<int>( mHeapHistoryCount ),
                1.0, 0.0, line );
            ImPlot::EndPlot();
        }

        ImGui::SeparatorText( MKT_LOC( "stats_allocations_categories" ).c_str() );
        if ( !mMemorySnapshot.mHeap.mEastlNamesEnabled ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "stats_allocations_release_names" ).c_str() );
        }
        imgui::widget::SearchFilter( "##HeapCategoryFilter", mHeapCategoryFilter,
            MKT_LOC( "stats_allocations_search" ), -1.0f );
        std::array<core::usize, memory::kAllocationCategoryCapacity> order{};
        for ( core::usize index{}; index < mMemorySnapshot.mHeap.mCategoryCount; ++index ) {
            order[index] = index;
        }
        eastl::sort( order.begin(), order.begin() + mMemorySnapshot.mHeap.mCategoryCount,
            [this, kind]( core::usize left, core::usize right ) {
                return mMemorySnapshot.mHeap.mCategories[left].mKinds[kind].mLiveBytes > mMemorySnapshot.mHeap.mCategories[right].mKinds[kind].mLiveBytes;
            } );
        if ( BeginMemoryTable( "HeapCategories", 5, 52.0f, 9.0f ) ) {
            ImGui::TableSetupColumn( MKT_LOC( "stats_allocations_category" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 20.0f );
            ImGui::TableSetupColumn( MKT_LOC( "stats_allocations_live_bytes" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.0f );
            ImGui::TableSetupColumn( MKT_LOC( "stats_allocations_live_blocks" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.0f );
            ImGui::TableSetupColumn( MKT_LOC( "stats_allocations_count" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.0f );
            ImGui::TableSetupColumn( MKT_LOC( "memory_retained_delta" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.0f );
            ImGui::TableHeadersRow();
            for ( core::usize index{}; index < mMemorySnapshot.mHeap.mCategoryCount; ++index ) {
                const auto& category{ mMemorySnapshot.mHeap.mCategories[order[index]] };
                const auto& values{ category.mKinds[kind] };
                if ( ( values.mAllocations == 0 && values.mFailures == 0 ) || !mHeapCategoryFilter.PassFilter( category.mName.data() ) ) {
                    continue;
                }
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted( category.mName.data() );
                imgui::widget::ItemTooltip( "%s", category.mName.data() );
                ImGui::TableNextColumn();
                MetricValue( AllocationMemory( values.mLiveBytes ).c_str() );
                ImGui::TableNextColumn();
                MetricValue( string::Format( "{}", values.mLiveAllocations ).c_str() );
                ImGui::TableNextColumn();
                MetricValue( string::Format( "{}", values.mAllocations ).c_str() );
                ImGui::TableNextColumn();
                if ( mMemoryHasBaseline ) {
                    const auto &comparison{ mMemoryHasComparison ? mMemoryComparison : mMemorySnapshot };
                    const auto delta{ memory::MemoryProfiler::GetCountersDifference(
                        mMemoryBaseline.mHeap.mCategories[order[index]].mKinds[kind],
                        comparison.mHeap.mCategories[order[index]].mKinds[kind] ) };
                    MetricValue( SignedMemory( delta.mLiveBytes ).c_str() );
                }
                else {
                    MetricValue( "-" );
                }
            }
            ImGui::EndTable();
        }

        if ( ImGui::TreeNode( MKT_LOC( "stats_allocations_sizes" ).c_str() ) ) {
            if ( Metrics( "HeapSizes" ) ) {
                for ( core::usize bucket{}; bucket < memory::kAllocationSizeLimits.size(); ++bucket ) {
                    const auto& values{ mMemorySnapshot.mHeap.mSizes[kind][bucket] };
                    const auto limit{ memory::kAllocationSizeLimits[bucket] };
                    const auto label{ bucket + 1 == memory::kAllocationSizeLimits.size()
                        ? string::Format( "> {}", AllocationMemory( memory::kAllocationSizeLimits[bucket - 1] ) )
                        : string::Format( "{} - {}", AllocationMemory( bucket ? memory::kAllocationSizeLimits[bucket - 1] + 1 : 0 ), AllocationMemory( limit ) ) };
                    Row( label.c_str(), string::Format( "{} / {}", values.mLiveAllocations, AllocationMemory( values.mLiveBytes ) ).c_str() );
                }
                ImGui::EndTable();
            }
            ImGui::TextWrapped( "%s", MKT_LOC( "stats_allocations_sizes_help" ).c_str() );
            ImGui::TreePop();
        }
        ImGui::TextDisabled( "%s: %s", MKT_LOC( "stats_allocations_tracker" ).c_str(), AllocationMemory( mMemorySnapshot.mHeap.mTrackerBytes ).c_str() );
    }

    auto StatsPanel::DrawSceneInfo() -> void {
        MKT_BEGIN_PROFILER();

        if ( !ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "stats_scene", "Scene" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        if ( mSnapshot.scene.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "stats_no_active_scene" ).c_str() );
            return;
        }

        ImGui::Text( "%s | %s", mSnapshot.scene.c_str(), mSnapshot.sceneState.c_str() );

        if ( Metrics( "SceneMetrics" ) ) {
            Row( MKT_LOC( "stats_render_resolution" ).c_str(), string::Format( "{} x {}", mSnapshot.renderWidth, mSnapshot.renderHeight ).c_str() );
            Row( MKT_LOC( "stats_entities_meshes" ).c_str(), string::Format( "{} / {}", mSnapshot.entities, mSnapshot.meshes ).c_str() );
            Row( MKT_LOC( "stats_lights_text_components" ).c_str(), string::Format( "{} / {}", mSnapshot.lights, mSnapshot.texts ).c_str() );

            if ( const auto &grid{ mSnapshot.lightGrid }; grid.mCapacity > 0 ) {
                Row( MKT_LOC( "stats_light_grid" ).c_str(), string::Format( "{} / {} / {}", grid.mMostInCluster, grid.mNeeded, grid.mCapacity ).c_str(),
                    MKT_LOC( "stats_light_grid_help" ).c_str() );
            }

            if ( const auto &surfaces{ mSnapshot.surfaces }; surfaces.mLayerCapacity > 0 ) {
                Row( MKT_LOC( "stats_layered_pixels" ).c_str(), string::Format( "{} / {}", surfaces.mLayeredPixels, surfaces.mLayerCapacity ).c_str(),
                    MKT_LOC( "stats_layered_pixels_help" ).c_str() );
            }

            Row( MKT_LOC( "stats_decals_spawned" ).c_str(), string::Format( "{} / {}", mSnapshot.decals, mSnapshot.spawnedDecals ).c_str() );

            if ( const auto &binning{ mSnapshot.decalBinning }; binning.mValid ) {
                const auto clusters{ string::Format( "{} / {}", binning.mDecals, binning.mMostInCluster ) };
                Row( MKT_LOC( "stats_decal_clusters" ).c_str(), clusters.c_str(), MKT_LOC( "stats_decal_clusters_help" ).c_str() );
            }
            Row( MKT_LOC( "stats_reflection_probes" ).c_str(), string::Format( "{} / {}", mSnapshot.reflectionProbes, mSnapshot.savedReflectionProbes ).c_str() );
            Row( MKT_LOC( "stats_rigid_bodies_colliders" ).c_str(), string::Format( "{} / {}", mSnapshot.rigidBodies, mSnapshot.colliders ).c_str() );
            Row( MKT_LOC( "stats_destructibles" ).c_str(), string::Format( "{} / {}", mSnapshot.destructibles, mSnapshot.loosePieces ).c_str() );
            Row( MKT_LOC( "stats_audio_sources_playing" ).c_str(), string::Format( "{} / {}", mSnapshot.audioSources, mSnapshot.playingAudio ).c_str() );
            ImGui::EndTable();
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "stats_component_counts_include_inactive_entities" ).c_str() );
    }

    auto StatsPanel::DrawCrashTests() -> void {
        MKT_BEGIN_PROFILER();

        if ( !ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "stats_crash_tests", "GPU crash tests" ).c_str() ) ) {
            return;
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "stats_crash_tests_help" ).c_str() );
        ImGui::Checkbox( imgui::widget::LocalizedLabel( "stats_crash_tests_confirm", "I saved my work" ).c_str(), &mCrashTestsUnlocked );
        ImGui::BeginDisabled( !mCrashTestsUnlocked );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "stats_crash_endless_loop", "Endless loop" ).c_str() ) ) {
            renderer::RequestCrashTest( renderer::CrashTest::eEndlessLoop );
        }

        ImGui::SameLine();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "stats_crash_invalid_address", "Invalid address" ).c_str() ) ) {
            renderer::RequestCrashTest( renderer::CrashTest::eInvalidAddress );
        }

        ImGui::EndDisabled();
    }
}// namespace mikoto::editor
