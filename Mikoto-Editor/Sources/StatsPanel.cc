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


#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>

#include <imgui_internal.h>
#include <implot.h>

#include <Assets/AssetRegistryService.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/SystemStats.hh>
#include <Core/TimeService.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/PartColors.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/RendererRows.hh>
#include <Application/RendererTools.hh>

#include <Panels/StatsPanel.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ReflectionProbes/ReflectionProbeWorld.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Components/AudioRuntime.hh>
#include <Scene/Components/DecalComponent.hh>
#include <Scene/Components/DestructibleComponent.hh>
#include <Scene/Components/ReflectionProbeComponent.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr f32 kMillisecondsPerSecond{ 1000.0f };
    static constexpr eastl::array<i32, 9> kFrameRates{ 30, 60, 120, 144, 165, 180, 210, 240, 260 };

    // Whether the processor or the GPU Device limits the frame. A small dead band keeps the word from flickering.
    static constexpr f64 kLimitRatio{ 1.1 };
    static constexpr f64 kGpuSampleTimeoutSeconds{ 2.0 };

    // In font sizes.
    static constexpr f32 kPlotHeight{ 8.0f };
    static constexpr f32 kBudgetWidth{ 6.0f };
    static constexpr f32 kRefreshWidth{ 10.0f };
    static constexpr f32 kUseBarHeight{ 0.3f };
    static constexpr f32 kUseMinimumBar{ 1.5f };
    static constexpr f32 kPlotPadding{ 0.6f };
    static constexpr f32 kPlotMargin{ 0.5f }; /**< above and below it, for half a number of the scale */
    static constexpr f32 kPagePadding{ 0.7f };
    static constexpr f32 kBudgetBarHeight{ 0.9f };

    // Of a bar's height.
    static constexpr f32 kBarRounding{ 0.25f };

    // From this share on, a bar warns.
    static constexpr f32 kNearlyFull{ 0.9f };

    // The height of the history of frames, in budgets, and the usual frames above and below which it changes. They lie far
    // apart, so that it doesn't go back and forth.
    static constexpr f64 kPlotHeadroom{ 1.25 };
    static constexpr f64 kPlotGrowth{ 1.1 };
    static constexpr f64 kPlotShrinkage{ 0.4 };

    // In pixels.
    static constexpr f32 kFrameLineWidth{ 1.5f };
    static constexpr f32 kBudgetDot{ 2.0f };
    static constexpr f32 kBudgetDotDistance{ 6.0f };

    static constexpr auto kCpuColor{ part_color::kBlue };
    static constexpr auto kGpuColor{ part_color::kGreen };

    enum class FrameLimit : u8 {
        eUnknown,
        eCpu,
        eGpu,
        eBalanced,
    };

    MKT_NODISCARD static auto GetFrameLimit( const FrameSummary &cpu, const FrameSummary &gpu ) -> FrameLimit {
        if ( cpu.mCount == 0 || gpu.mCount == 0 ) {
            return FrameLimit::eUnknown;
        }

        return gpu.mAverageMs > cpu.mAverageMs * kLimitRatio ? FrameLimit::eGpu :
               cpu.mAverageMs > gpu.mAverageMs * kLimitRatio ? FrameLimit::eCpu : FrameLimit::eBalanced;
    }

    MKT_NODISCARD static auto GetShare( const u64 part, const u64 total ) -> f32 {
        return total ? static_cast<f32>( static_cast<f64>( part ) / static_cast<f64>( total ) ) : 0.0f;
    }

    // A bar that is filled up to a share, in the theme's colors.
    static auto DrawBarAt( const ImVec2 &minimum, const ImVec2 &size, const f32 share, const ImU32 color ) -> void {
        const auto rounding{ size.y * kBarRounding };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, { minimum.x + size.x, minimum.y + size.y }, ImGui::GetColorU32( ImGuiCol_FrameBg ), rounding );
        draw->AddRectFilled( minimum, { minimum.x + size.x * glm::clamp( share, 0.0f, 1.0f ), minimum.y + size.y }, color, rounding );
    }

    static auto DrawBar( const f32 share, const f32 height, const ImU32 color ) -> void {
        const ImVec2 size{ ImGui::GetContentRegionAvail().x, height };
        DrawBarAt( ImGui::GetCursorScreenPos(), size, share, color );
        ImGui::Dummy( size );
    }

    // "6.27 of 31.17 GB". The unit of the first number only shows when it is another one.
    MKT_NODISCARD static auto FormatUsedMemory( const u64 used, const u64 total ) -> eastl::string {
        auto first{ FormatMemory( used ) };

        if ( total == 0 ) {
            return first;
        }

        const auto second{ FormatMemory( total ) };

        if ( const auto unit{ first.rfind( ' ' ) }; first.substr( unit ) == second.substr( second.rfind( ' ' ) ) ) {
            first.resize( unit );
        }

        return string::Format( fmt::runtime( MKT_LOC( "stats_used_of" ).c_str() ), first, second );
    }

    // "Limits the frame" and the like: a localized text with values in it.
    template<typename... Values>
    MKT_NODISCARD static auto FormatText( const cstr key, Values &&...values ) -> eastl::string {
        return string::Format( fmt::runtime( MKT_LOC( key ).c_str() ), eastl::forward<Values>( values )... );
    }

    StatsPanel::StatsPanel( const StatsPanelCreateInfo &info )
        : Panel{ "Stats", "Panel", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_TABLE_CHART, mPanelName );
        SelectOwner( {} );
    }

    // =================================================
    // Reading

    auto StatsPanel::CaptureFrameTimings() -> void {
        const auto *system{ RenderSystem::GetPtr() };

        if ( !system ) {
            return;
        }

        ( void )mCpuHistory.Push( as<f32>( system->GetCpuFrameMilliseconds() / 1000.0 ) );

        // One view's share of the frame, matching the resolution of the Scene tab.
        const auto *measured{ mState ? GetMeasuredRenderer( *mState ) : nullptr };
        const auto view{ measured ? GetGraphInspection( *measured ).GetGpuView() : GpuView::kNone };

        if ( view != mTimedView ) {
            mGpuHistory.Clear();
            mTimedView = view;
        }

        const auto now{ TimeService::Get()->GetTime() };

        if ( const auto &profiler{ system->GetContext()->GetGpuProfiler() }; profiler.GetCaptureCount() != 0 && profiler.GetCapture().mFrame != mTimedFrame ) {
            mTimedFrame = profiler.GetCapture().mFrame;

            if ( const auto milliseconds{ profiler.GetViewMilliseconds( view ) }; milliseconds > 0.0 && mGpuHistory.Push( as<f32>( milliseconds / 1000.0 ) ) ) {
                mLastGpuSampleTime = now;
            }
        }

        // Never label a stopped or replaced view with an old result.
        if ( mGpuHistory.Count() && now - mLastGpuSampleTime > kGpuSampleTimeoutSeconds ) {
            mGpuHistory.Clear();
        }

        mCpuFrames = mCpuHistory.Summarize();
        mGpuFrames = mGpuHistory.Summarize();
    }

    auto StatsPanel::Capture() -> void {
        MKT_BEGIN_PROFILER();
        mFrames = mHistory.Summarize();
        CaptureSystem();
        CaptureStreaming();
        CaptureScene();

        // Last, so that the strings of the others don't look like lasting allocations.
        CaptureMemory();
        mIsCaptured = true;
    }

    // Several types may share one queue.
    MKT_NODISCARD static auto CountPendingSubmissions( rhi::IGpuDevice &device ) -> usize {
        eastl::fixed_vector<const rhi::IQueue *, 3> queues{};
        usize count{};

        for ( const auto type: { rhi::QueueType::eGraphics, rhi::QueueType::eCompute, rhi::QueueType::eTransfer } ) {
            const auto *queue{ device.GetQueue( type ) };

            if ( queue && eastl::find( queues.begin(), queues.end(), queue ) == queues.end() ) {
                queues.push_back( queue );
                count += queue->GetPendingSubmissionCount();
            }
        }

        return count;
    }

    auto StatsPanel::CaptureSystem() -> void {
        auto &stats{ SystemStats::Get() };
        const auto *apiName{ rhi::GetGraphicsApiName( RenderSystem::Get()->GetActiveGraphicsApi() ) };

        mSystem = {
            .mApi = apiName ? eastl::string{ apiName } : MKT_LOC( "stats_unknown" ),
            .mCpuPercent = stats->GetCpuUsage(),
            .mUptime = TimeService::Get()->GetTime(),
            .mTotalRam = as<u64>( stats->GetTotalRam() ),
            .mAvailableRam = as<u64>( stats->GetFreeRam() ),
            .mProcessRam = as<u64>( stats->GetProcessRamUsage() ),
        };

        mSystem.mCpu = stats->GetCpuName();

        auto *device{ RenderSystem::Get()->GetGpuDevice() };

        if ( !device ) {
            return;
        }

        const auto process{ device->GetProcessMemoryUsage() };
        mSystem.mGpu = device->GetDeviceName();
        mSystem.mGpuHeap = device->GetMemoryUsage();
        mSystem.mHasGpuMemory = process.mAvailable;
        mSystem.mProcessVram = process.mLocalBytes;
        mSystem.mProcessSharedRam = process.mSharedBytes;
        mSystem.mSubmissions = CountPendingSubmissions( *device );
        const auto *lifetimes{ device->GetLifetimes() };
        mSystem.mWaitingObjects = lifetimes ? lifetimes->GetStatistics().mWaitingObjects : 0;

        if ( const auto *heap{ device->GetDescriptorHeap() } ) {
            const auto statistics{ heap->GetStatistics() };
            const auto textures{ static_cast<usize>( rhi::DescriptorKind::eTexture ) };
            mSystem.mShaderTextures = statistics.mUsed[textures];
            mSystem.mShaderTextureCapacity = statistics.mCapacity[textures];
        }
    }

    auto StatsPanel::CaptureStreaming() -> void {
        mStreaming = {};

        if ( auto *assets{ asset::AssetRegistryService::GetPtr() }; assets && assets->IsInitialized() ) {
            const auto streaming{ assets->GetStreamingStatistics() };
            mStreaming.mResidentCpu = streaming.mResidentPayload.mCpuBytes;
            mStreaming.mResidentGpu = streaming.mResidentPayload.mGpuBytes;
            mStreaming.mReservedCpu = streaming.mReserved.mCpuBytes;
            mStreaming.mReservedGpu = streaming.mReserved.mGpuBytes;
            mStreaming.mQueued = streaming.mQueued;
            mStreaming.mLoading = streaming.mLoading;
            mStreaming.mEvicted = streaming.mEvictedAssets;
            mStreaming.mIsOverBudget = streaming.mOverBudget;
            mStreaming.mTextures = assets->GetResidencyStatistics();
        }

        const auto &shares{ RenderSystem::Get()->GetMemoryShares() };
        mStreaming.mRayClusterBytes = shares.GetHeld( MemoryUser::eRayClusters );
        mStreaming.mRayClusterLimit = shares.GetLimit( MemoryUser::eRayClusters );

        if ( const auto *measured{ mState ? GetMeasuredRenderer( *mState ) : nullptr } ) {
            mStreaming.mClusters = GetDiagnostics( *measured ).GetClusterStatistics();
        }
    }

    auto StatsPanel::CaptureScene() -> void {
        mScene = {};

        if ( const auto *measured{ mState ? GetMeasuredRenderer( *mState ) : nullptr } ) {
            const auto &renderer{ *measured };
            const auto &diagnostics{ GetDiagnostics( renderer ) };
            const auto dimensions{ rhi::InferDimensions( renderer.GetRenderResolution() ) };
            mScene.mResolution = { as<u32>( dimensions.first ), as<u32>( dimensions.second ) };
            mScene.mDecalBinning = diagnostics.GetDecalDiagnostics();
            mScene.mLightGrid = diagnostics.GetLightGridStatistics();
            mScene.mSurfaces = diagnostics.GetSurfaceStatistics();
        }

        if ( !mState || !mState->mActiveScene ) {
            return;
        }

        const auto &scene{ *mState->mActiveScene };
        const auto &registry{ scene.GetRegistry() };
        mScene.mName = scene.GetName();
        mScene.mState = MKT_LOC( scene.IsPlaying() ? "stats_playing" : scene.IsSimulating() ? "stats_simulating" : "stats_editing" );
        mScene.mActors = scene.GetActors().size();
        mScene.mMeshes = registry.view<scene::MeshComponent>().size();
        mScene.mLights = registry.view<scene::LightComponent>().size();
        mScene.mTexts = registry.view<scene::TextComponent>().size();
        mScene.mDecals = registry.view<scene::DecalComponent>().size();
        mScene.mRigidBodies = registry.view<scene::RigidBodyComponent>().size();
        mScene.mDestructibles = registry.view<scene::DestructibleComponent>().size();
        mScene.mLoosePieces = scene.GetPhysics() ? scene.GetPhysics()->GetLoosePieceCount() : 0;
        mScene.mAudioSources = registry.view<scene::AudioSourceComponent>().size();
        mScene.mColliders =
            registry.view<scene::BoxColliderComponent>().size() +
            registry.view<scene::SphereColliderComponent>().size() +
            registry.view<scene::CapsuleColliderComponent>().size() +
            registry.view<scene::MeshColliderComponent>().size();

        const auto *decalPool{ scene::FindDecalPool( scene ) };
        mScene.mSpawnedDecals = decalPool ? decalPool->GetDecals().size() : 0;

        const auto *probeCubes{ scene.GetRenderState()->FindReflectionProbes() };

        for ( auto [entity, probe, tag]: registry.view<scene::ReflectionProbeComponent, scene::TagComponent>().each() ) {
            ++mScene.mProbes;

            if ( probe.mMode == scene::ReflectionProbeMode::eBaked && probeCubes &&
                 probeCubes->GetBakeState( static_cast<u64>( tag.GetGuid() ) ) == ReflectionProbeBakeState::eSaved ) {
                ++mScene.mSavedProbes;
            }
        }

        for ( auto [entity, voice]: registry.view<scene::AudioVoice>().each() ) {
            if ( const auto source{ voice.GetSource() }; source && source->IsPlaying() ) {
                ++mScene.mPlayingAudio;
            }
        }
    }

    auto StatsPanel::Reset() -> void {
        mHistory.Clear();
        mCpuHistory.Clear();
        mGpuHistory.Clear();
        mFrames = {};
        mCpuFrames = {};
        mGpuFrames = {};
        mElapsed = 0.0f;
        mOwners.ClearHistory();

        for ( usize kind{}; kind < memory::kAllocationKindCount; ++kind ) {
            mHeapRates[kind].mPeak = mMemory.mHeap.mKinds[kind].mLiveBytes;
        }
    }

    // =================================================
    // Window

    auto StatsPanel::OnRender( const float timeStep ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope allocations{ "Editor/Stats" };

        if ( !mPanelIsVisible ) {
            return;
        }

        if ( !mIsPaused ) {
            CaptureFrameTimings();

            if ( mHistory.Push( timeStep ) ) {
                mElapsed += timeStep;

                if ( !mIsCaptured || mElapsed >= mInterval ) {
                    Capture();
                    mElapsed = std::fmod( mElapsed, mInterval );
                }
            }
        }

        ImGui::SetNextWindowSize( { 600, 900 }, ImGuiCond_FirstUseEver );

        // The overview and the tabs reach the window's edges.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) };
        ImGui::PopStyleVar();

        if ( isOpen ) {
            mPanelIsFocused = ImGui::IsWindowFocused();
            mPanelIsHovered = ImGui::IsWindowHovered();

            if ( mIsCaptured ) {
                DrawOverview();
                DrawTabs();
            } else {
                ImGui::TextDisabled( "%s", MKT_LOC( "stats_waiting_for_a_valid_frame_sample" ).c_str() );
            }
        }

        ImGui::End();
    }

    auto StatsPanel::DrawOverview() -> void {
        const auto fontSize{ ImGui::GetFontSize() };

        if ( imgui::widget::BeginStrip( "Overview", {}, { fontSize * kPagePadding, fontSize * kPagePadding }, ImGuiChildFlags_AutoResizeY ) ) {
            const auto uses{ GetUses() };
            f32 nameWidth{};
            f32 valueWidth{};

            for ( const auto &use: uses ) {
                nameWidth = glm::max( nameWidth, ImGui::CalcTextSize( MKT_LOC( use.mNameKey ).c_str() ).x );
                valueWidth = glm::max( valueWidth, ImGui::CalcTextSize( use.mValue.c_str() ).x );
            }

            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2{ fontSize * kPagePadding, 0.0f } );

            for ( const auto &use: uses ) {
                DrawUse( use, nameWidth, valueWidth );
            }

            ImGui::PopStyleVar();
        }

        ImGui::EndChild();

        // The tabs follow without a gap.
        ImGui::SetCursorScreenPos( { ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y } );
    }

    auto StatsPanel::GetUses() const -> eastl::array<Use, 4> {
        const auto budget{ kMillisecondsPerSecond / as<f32>( kFrameRates[mBudget] ) };
        const auto limit{ GetFrameLimit( mCpuFrames, mGpuFrames ) };
        const auto getMemory{ [this]( const cstr nameKey, const MemoryPool pool ) {
            const auto used{ mOwners.GetUsedBytes( pool ) };
            const auto total{ mOwners.GetTotalBytes( pool ) };
            return Use{
                .mNameKey = nameKey,
                .mValue = FormatUsedMemory( used, total ),
                .mShare = GetShare( used, total ),
                .mTab = Tab::eMemory,
                .mPool = pool,
            };
        } };

        auto mainMemory{ getMemory( "memory_pool_main", MemoryPool::eMain ) };

        // Every program shares the main memory, so the line shows what all of them use.
        if ( mSystem.mTotalRam > 0 ) {
            const auto used{ mSystem.mTotalRam - eastl::min( mSystem.mAvailableRam, mSystem.mTotalRam ) };
            const auto own{ eastl::min( mOwners.GetUsedBytes( MemoryPool::eMain ), used ) };
            mainMemory.mValue = FormatUsedMemory( used, mSystem.mTotalRam );
            mainMemory.mHelp = string::Format( fmt::runtime( MKT_LOC( "stats_main_memory_help" ).c_str() ),
                FormatMemory( own ), FormatMemory( used - own ), FormatMemory( mSystem.mTotalRam - used ) );
            mainMemory.mShare = GetShare( used, mSystem.mTotalRam );
            mainMemory.mOwnShare = GetShare( own, mSystem.mTotalRam );
        }

        return {
            Use{
                .mNameKey = "stats_tile_frame",
                .mValue = FormatText( "stats_milliseconds_of", mFrames.mAverageMs, budget ),
                .mShare = as<f32>( mFrames.mAverageMs ) / budget,
                .mTab = Tab::eFrame,
            },
            Use{
                .mNameKey = "stats_tile_gpu",
                .mValue = mGpuFrames.mCount ? FormatText( "stats_milliseconds_of", mGpuFrames.mAverageMs, budget ) : eastl::string{ "-" },
                .mHelp = MKT_LOC( limit == FrameLimit::eGpu ? "stats_limits_frame" : limit == FrameLimit::eCpu ? "stats_waits_for_cpu" : "stats_one_view" ),
                .mShare = as<f32>( mGpuFrames.mAverageMs ) / budget,
                .mTab = Tab::eFrame,
            },
            mainMemory,
            getMemory( "memory_pool_graphics", MemoryPool::eGraphics ),
        };
    }

    auto StatsPanel::DrawUse( const Use &use, const f32 nameWidth, const f32 valueWidth ) -> void {
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ ImGui::GetContentRegionAvail().x, ImGui::GetTextLineHeight() + ImGui::GetFontSize() * kUseBarHeight };
        const auto gap{ ImGui::GetFontSize() * kPagePadding };

        // The whole line opens its tab.
        if ( ImGui::InvisibleButton( use.mNameKey, { glm::max( size.x, 1.0f ), size.y } ) ) {
            mTab = use.mTab;

            if ( use.mPool && *use.mPool != mPool ) {
                mPool = *use.mPool;
                SelectOwner( {} );
            }
        }

        const bool isHovered{ ImGui::IsItemHovered() };

        if ( isHovered ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        if ( !use.mHelp.empty() ) {
            imgui::widget::TooltipText( use.mHelp );
        }

        // The number always has room; the bar goes first, then the end of the name.
        const auto valueLeft{ minimum.x + size.x - ImGui::CalcTextSize( use.mValue.c_str() ).x };
        const auto textTop{ minimum.y + ( size.y - ImGui::GetTextLineHeight() ) * 0.5f };
        const auto quiet{ ImGui::GetColorU32( isHovered ? ImGuiCol_Text : ImGuiCol_TextDisabled ) };
        const auto nameRight{ glm::max( valueLeft - gap, minimum.x ) };

        auto *draw{ ImGui::GetWindowDrawList() };
        ImGui::PushStyleColor( ImGuiCol_Text, quiet );
        ImGui::RenderTextEllipsis( draw, { minimum.x, textTop }, { nameRight, minimum.y + size.y }, nameRight, MKT_LOC( use.mNameKey ).c_str(), nullptr, nullptr );
        ImGui::PopStyleColor();
        draw->AddText( { valueLeft, textTop }, ImGui::GetColorU32( ImGuiCol_Text ), use.mValue.c_str() );

        const ImVec2 barSize{ size.x - nameWidth - valueWidth - gap * 2.0f, ImGui::GetFontSize() * kUseBarHeight };

        if ( barSize.x >= ImGui::GetFontSize() * kUseMinimumBar ) {
            const ImVec2 barMinimum{ minimum.x + nameWidth + gap, minimum.y + ( size.y - barSize.y ) * 0.5f };
            const auto accent{ imgui::GetColorU32( imgui::ThemeColor::eAccent ) };
            const auto usual{ use.mOwnShare > 0.0f ? ImGui::GetColorU32( ImGuiCol_TextDisabled ) : accent };
            const auto color{ use.mShare > 1.0f ? imgui::GetColorU32( imgui::ThemeColor::eError ) : use.mShare > kNearlyFull ? imgui::GetColorU32( imgui::ThemeColor::eWarning ) : usual };
            DrawBarAt( barMinimum, barSize, use.mShare, color );

            if ( use.mOwnShare > 0.0f ) {
                draw->AddRectFilled( barMinimum, { barMinimum.x + barSize.x * use.mOwnShare, barMinimum.y + barSize.y }, accent, barSize.y * kBarRounding, ImDrawFlags_RoundCornersLeft );
            }
        }
    }

    auto StatsPanel::DrawTabs() -> void {
        struct Page {
            cstr mNameKey{};
            void ( StatsPanel::*mDraw )(){};
        };

        // In the order of Tab.
        static constexpr eastl::array<Page, static_cast<usize>( Tab::eCount )> kPages{
            Page{ "stats_tab_frame", &StatsPanel::DrawFrame },
            Page{ "stats_tab_memory", &StatsPanel::DrawMemory },
            Page{ "stats_tab_streaming", &StatsPanel::DrawStreaming },
            Page{ "stats_tab_scene", &StatsPanel::DrawScene },
            Page{ "stats_tab_recording", &StatsPanel::DrawRecording },
        };

        // The last one only shows once something was recorded.
        const usize count{ mRecording.mStartedNs != 0 ? kPages.size() : kPages.size() - 1 };
        eastl::array<cstr, kPages.size()> names{};

        for ( usize index{}; index < count; ++index ) {
            names[index] = MKT_LOC( kPages[index].mNameKey ).c_str();
        }

        const auto &style{ ImGui::GetStyle() };
        const auto pause{ imgui::widget::LocalizedLabel( mIsPaused ? "stats_resume" : "stats_pause", "Pause" ) };
        const auto pauseWidth{ ImGui::CalcTextSize( pause.c_str(), nullptr, true ).x + style.FramePadding.x * 2.0f };
        const auto buttonsWidth{ pauseWidth + style.ItemInnerSpacing.x + ImGui::GetFrameHeight() };

        auto selected{ glm::min( static_cast<usize>( mTab ), count - 1 ) };
        imgui::widget::TabStrip( "Tabs", { names.data(), count }, selected, buttonsWidth + style.WindowPadding.x );
        mTab = static_cast<Tab>( selected );

        // The buttons at the strip's right end.
        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };
        ImGui::SetCursorScreenPos( { maximum.x - style.WindowPadding.x - buttonsWidth, ( minimum.y + maximum.y - ImGui::GetFrameHeight() ) * 0.5f } );

        if ( ImGui::Button( pause.c_str(), { pauseWidth, 0.0f } ) ) {
            mIsPaused = !mIsPaused;
        }

        imgui::widget::TooltipText( MKT_LOC( "stats_pause_help" ) );
        ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );

        if ( imgui::widget::IconButton( "OpenOptions", ICON_MD_MORE_VERT, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
            ImGui::OpenPopup( "Options" );
        }

        DrawOptions();

        // The page, which scrolls by itself.
        ImGui::SetCursorScreenPos( { minimum.x, maximum.y } );
        const auto &page{ kPages[selected] };
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{ ImGui::GetFontSize() * kPagePadding, ImGui::GetFontSize() * kPagePadding } );
        const bool isVisible{ ImGui::BeginChild( page.mNameKey, {}, ImGuiChildFlags_AlwaysUseWindowPadding ) };
        ImGui::PopStyleVar();

        if ( isVisible ) {
            ( this->*page.mDraw )();
        }

        ImGui::EndChild();
    }

    auto StatsPanel::DrawOptions() -> void {
        if ( !ImGui::BeginPopup( "Options" ) ) {
            return;
        }

        if ( ImGui::MenuItem( MKT_LOC( "stats_reset_history" ).c_str() ) ) {
            Reset();
        }

        if ( ImGui::MenuItem( MKT_LOC( "stats_copy_summary" ).c_str() ) ) {
            const auto graphicsMemory{ mSystem.mHasGpuMemory ? FormatMemory( mSystem.mProcessVram ) : MKT_LOC( "stats_unavailable" ) };
            const auto summary{ FormatText( "stats_clipboard_summary", mFrames.mFps, mFrames.mAverageMs, mFrames.mP95Ms, mFrames.mWorstMs, mSystem.mCpuPercent,
                FormatMemory( mSystem.mProcessRam ), graphicsMemory, mScene.mName, mScene.mState ) };
            ImGui::SetClipboardText( summary.c_str() );
        }

        ImGui::Separator();
        const auto label{ InlineLabel( imgui::widget::LocalizedLabel( "stats_system_refresh" ), ImGui::GetFontSize() * kRefreshWidth ) };

        if ( ImGui::SliderFloat( label.c_str(), &mInterval, 0.1f, 2.0f, "%.1f s", ImGuiSliderFlags_AlwaysClamp ) ) {
            SystemStats::Get()->SetUpdateFrequency( mInterval );
        }

        ImGui::EndPopup();
    }

    // =================================================
    // Frame

    auto StatsPanel::DrawFrame() -> void {
        DrawFrameLimit();
        DrawFrameHistory();
        DrawFrameTimes();

        if ( imgui::widget::Section( "renderer_statistics" ) ) {
            DrawRendererNumbers();
        }

        if ( imgui::widget::Section( "stats_this_computer" ) ) {
            DrawSystem();
        }
    }

    auto StatsPanel::DrawFrameLimit() -> void {
        const auto getKey{ []( const FrameLimit limit ) -> cstr {
            switch ( limit ) {
                case FrameLimit::eCpu:
                    return "stats_limited_by_cpu";
                case FrameLimit::eGpu:
                    return "stats_limited_by_gpu";
                case FrameLimit::eBalanced:
                    return "stats_limited_by_both";
                default:
                    return "stats_limited_by_unknown";
            }
        } };

        ImGui::AlignTextToFramePadding();
        imgui::widget::StrongText( MKT_LOC( getKey( GetFrameLimit( mCpuFrames, mGpuFrames ) ) ).c_str() );
        imgui::widget::TooltipText( MKT_LOC( "stats_frame_bound_help" ) );

        // At the right end, or in a line of its own when there is no room.
        const auto &name{ MKT_LOC( "stats_frame_budget" ) };
        const auto pickerWidth{ ImGui::GetFontSize() * kBudgetWidth };
        const auto width{ ImGui::CalcTextSize( name.c_str() ).x + ImGui::GetStyle().ItemInnerSpacing.x + pickerWidth };
        ImGui::SameLine();

        if ( const auto space{ ImGui::GetContentRegionAvail().x - width }; space > 0.0f ) {
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + space );
        } else {
            ImGui::NewLine();
        }

        const auto current{ string::Format( "{} FPS", kFrameRates[mBudget] ) };

        if ( !imgui::widget::BeginDropdown( InlineLabel( imgui::widget::LocalizedLabel( "stats_frame_budget" ), pickerWidth ).c_str(), current.c_str() ) ) {
            return;
        }

        for ( usize index{}; index < kFrameRates.size(); ++index ) {
            if ( ImGui::Selectable( string::Format( "{} FPS", kFrameRates[index] ).c_str(), mBudget == index ) ) {
                mBudget = index;
                TimeService::Get()->SetFrameBudget( kMillisecondsPerSecond / as<f32>( kFrameRates[index] ) );
            }
        }

        ImGui::EndCombo();
    }

    // The processor and the GPU Device, frame by frame. The newest one is at the right end.
    auto StatsPanel::DrawFrameHistory() -> void {
        const auto budget{ kMillisecondsPerSecond / as<f64>( kFrameRates[mBudget] ) };
        const auto usual{ glm::max( mCpuFrames.mMedianMs, mGpuFrames.mMedianMs ) };

        // It goes by the budget and stays there: a slow frame leaves the plot instead of changing its scale. Only when the
        // usual frame has no room it gets twice as high, and lower again once there is plenty.
        while ( usual > budget * mPlotScale * kPlotGrowth ) {
            mPlotScale *= 2.0;
        }

        while ( mPlotScale > 1.0 && usual < budget * mPlotScale * kPlotShrinkage ) {
            mPlotScale *= 0.5;
        }

        const auto top{ budget * kPlotHeadroom * mPlotScale };
        const auto fontSize{ ImGui::GetFontSize() };
        const auto padding{ fontSize * kPlotPadding };
        const auto start{ ImGui::GetCursorScreenPos() };
        const ImVec2 plotSize{ ImGui::GetContentRegionAvail().x - padding * 2.0f, fontSize * kPlotHeight };
        const ImVec2 end{ start.x + plotSize.x + padding * 2.0f, start.y + plotSize.y + ImGui::GetTextLineHeightWithSpacing() + padding * 2.0f };
        f32 left{};

        // One dark box around the plot, its scale and what its colors mean.
        ImGui::GetWindowDrawList()->AddRectFilled( start, end, ImGui::GetColorU32( ImGuiCol_FrameBg ), ImGui::GetStyle().FrameRounding );
        ImGui::SetCursorScreenPos( { start.x + padding, start.y + padding } );

        ImPlot::PushStyleColor( ImPlotCol_FrameBg, ImVec4{} );
        ImPlot::PushStyleColor( ImPlotCol_PlotBg, ImGui::GetStyleColorVec4( ImGuiCol_WindowBg ) );
        ImPlot::PushStyleColor( ImPlotCol_PlotBorder, ImGui::GetStyleColorVec4( ImGuiCol_Border ) );
        ImPlot::PushStyleColor( ImPlotCol_AxisText, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImPlot::PushStyleVar( ImPlotStyleVar_PlotBorderSize, 1.0f );
        ImPlot::PushStyleVar( ImPlotStyleVar_PlotPadding, ImVec2{ 0.0f, fontSize * kPlotMargin } );

        // Still while the panel is paused, so that it can be moved and zoomed.
        if ( ImPlot::BeginPlot( "##FrameHistory", plotSize, ImPlotFlags_NoLegend | ImPlotFlags_NoMouseText ) ) {
            ImPlot::SetupAxes( nullptr, nullptr, ImPlotAxisFlags_NoDecorations, ImPlotAxisFlags_NoTickMarks );
            ImPlot::SetupAxesLimits( 0.0, as<f64>( FrameHistory::kCapacity - 1 ), 0.0, top, mIsPaused ? ImPlotCond_Once : ImPlotCond_Always );
            ImPlot::SetupAxisFormat( ImAxis_Y1, "%g ms" );

            const auto draw{ []( const cstr name, FrameHistory &history, const float3 &color ) {
                const auto getPoint{ []( const int index, void *data ) {
                    const auto &values{ *static_cast<const FrameHistory *>( data ) };
                    return ImPlotPoint{ as<f64>( FrameHistory::kCapacity - values.Count() + as<usize>( index ) ), as<f64>( values.At( as<usize>( index ) ) ) };
                } };
                ImPlotSpec line{};
                line.LineColor = { color.x, color.y, color.z, 1.0f };
                line.LineWeight = kFrameLineWidth;
                ImPlot::PlotLineG( name, getPoint, MKT_ADDRESSOF( history ), as<int>( history.Count() ), line );
            } };
            draw( "CPU", mCpuHistory, kCpuColor );
            draw( "GPU", mGpuHistory, kGpuColor );
            DrawFrameBudget( budget );
            DrawPointedFrame();
            left = ImPlot::GetPlotPos().x;
            ImPlot::EndPlot();
        }

        ImPlot::PopStyleVar( 2 );
        ImPlot::PopStyleColor( 4 );
        DrawFrameLegend( left );
        ImGui::SetCursorScreenPos( start );
        ImGui::Dummy( { end.x - start.x, end.y - start.y } );
        ImGui::Spacing();
    }

    // Dotted, so that it isn't mistaken for one of the times.
    auto StatsPanel::DrawFrameBudget( const f64 budget ) -> void {
        const auto limits{ ImPlot::GetPlotLimits() };

        // Moved out of sight, while the panel is paused.
        if ( budget < limits.Y.Min || budget > limits.Y.Max ) {
            return;
        }

        const auto minimum{ ImPlot::GetPlotPos() };
        const auto end{ minimum.x + ImPlot::GetPlotSize().x };
        const auto y{ std::round( ImPlot::PlotToPixels( 0.0, budget ).y ) };
        const auto color{ imgui::GetColorU32( imgui::ThemeColor::eWarning ) };
        auto *draw{ ImPlot::GetPlotDrawList() };
        ImPlot::PushPlotClipRect();

        for ( auto x{ minimum.x + kBudgetDotDistance }; x < end; x += kBudgetDotDistance ) {
            draw->AddRectFilled( { x, y - kBudgetDot * 0.5f }, { x + kBudgetDot, y + kBudgetDot * 0.5f }, color );
        }

        draw->AddText( { minimum.x + ImGui::GetStyle().ItemInnerSpacing.x, y + kBudgetDot }, color, string::Format( "{:.1f} ms", budget ).c_str() );
        ImPlot::PopPlotClipRect();
    }

    // The times of the frame under the mouse.
    auto StatsPanel::DrawPointedFrame() -> void {
        if ( !ImPlot::IsPlotHovered() ) {
            return;
        }

        const auto place{ as<i64>( std::round( ImPlot::GetPlotMousePos().x ) ) };
        const auto getTime{ [place]( const FrameHistory &history ) -> eastl::string {
            const auto index{ place - as<i64>( FrameHistory::kCapacity - history.Count() ) };
            return index >= 0 && index < as<i64>( history.Count() ) ? string::Format( "{:.2f} ms", history.At( as<usize>( index ) ) ) : eastl::string{ "-" };
        } };

        const auto minimum{ ImPlot::GetPlotPos() };
        const auto x{ std::round( ImPlot::PlotToPixels( as<f64>( place ), 0.0 ).x ) };
        ImPlot::GetPlotDrawList()->AddLine( { x, minimum.y }, { x, minimum.y + ImPlot::GetPlotSize().y }, ImGui::GetColorU32( ImGuiCol_TextDisabled ) );
        ImGui::SetTooltip( "%s  %s\n%s  %s", MKT_LOC( "stats_cpu" ).c_str(), getTime( mCpuHistory ).c_str(), MKT_LOC( "stats_gpu" ).c_str(), getTime( mGpuHistory ).c_str() );
    }

    // Under the plot, where it covers no frame.
    auto StatsPanel::DrawFrameLegend( const f32 left ) -> void {
        static constexpr f32 kSquare{ 0.65f };// In font sizes.
        static constexpr f32 kGap{ 1.2f };

        const auto &style{ ImGui::GetStyle() };
        const auto fontSize{ ImGui::GetFontSize() };
        const auto entry{ [&]( const cstr nameKey, const FrameSummary &summary, const float3 &color ) {
            const auto start{ ImGui::GetCursorScreenPos() };
            const auto size{ fontSize * kSquare };
            const auto top{ start.y + ( ImGui::GetTextLineHeight() - size ) * 0.5f };
            ImGui::Dummy( { size, ImGui::GetTextLineHeight() } );
            ImGui::GetWindowDrawList()->AddRectFilled( { start.x, top }, { start.x + size, top + size }, ImGui::GetColorU32( ImVec4{ color.x, color.y, color.z, 1.0f } ), kBudgetDot );
            ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
            ImGui::TextUnformatted( MKT_LOC( nameKey ).c_str() );
            ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
            ImGui::TextDisabled( "%s", summary.mCount ? string::Format( "{:.1f} ms", summary.mAverageMs ).c_str() : "-" );
        } };

        ImGui::SetCursorScreenPos( { glm::max( left, ImGui::GetCursorScreenPos().x ), ImGui::GetCursorScreenPos().y } );
        entry( "stats_cpu", mCpuFrames, kCpuColor );
        ImGui::SameLine( 0.0f, fontSize * kGap );
        entry( "stats_gpu", mGpuFrames, kGpuColor );
    }

    auto StatsPanel::DrawFrameTimes() -> void {
        if ( !BeginRendererRows( "FrameTimes" ) ) {
            return;
        }

        const auto &unavailable{ MKT_LOC( "stats_unavailable" ) };
        const auto getTime{ [&]( const FrameSummary &summary ) {
            return summary.mCount ? string::Format( "{:.2f} ms", summary.mAverageMs ) : unavailable;
        } };

        RendererMetricRow( MKT_LOC( "stats_cpu_frame_time" ).c_str(), getTime( mCpuFrames ).c_str(), MKT_LOC( "stats_cpu_frame_time_help" ).c_str() );
        RendererMetricRow( MKT_LOC( "stats_gpu_frame_time" ).c_str(), getTime( mGpuFrames ).c_str(), MKT_LOC( "stats_gpu_frame_time_help" ).c_str() );

        if ( const auto milliseconds{ imgui::ImGuiService::Get()->GetGpuMilliseconds() }; milliseconds > 0.0 ) {
            RendererMetricRow( MKT_LOC( "stats_interface_time" ).c_str(), string::Format( "{:.3f} ms", milliseconds ).c_str(), MKT_LOC( "stats_interface_time_help" ).c_str() );
        }

        if ( const auto *context{ RenderSystem::Get()->GetContext() }; context && context->GetPresentMilliseconds() > 0.0 ) {
            RendererMetricRow( MKT_LOC( "stats_present_time" ).c_str(), string::Format( "{:.3f} ms", context->GetPresentMilliseconds() ).c_str(),
                MKT_LOC( "stats_present_time_help" ).c_str() );
        }

        const auto window{ FormatText( "stats_window_help", FrameHistory::kCapacity ) };
        RendererMetricRow( MKT_LOC( "stats_median" ).c_str(), string::Format( "{:.2f} ms", mFrames.mMedianMs ).c_str(), window.c_str() );
        RendererMetricRow( MKT_LOC( "stats_95th_percentile" ).c_str(), string::Format( "{:.2f} ms", mFrames.mP95Ms ).c_str(), window.c_str() );
        RendererMetricRow( MKT_LOC( "stats_worst_frame" ).c_str(), string::Format( "{:.2f} ms", mFrames.mWorstMs ).c_str(), window.c_str() );
        EndNumberTable();
    }

    static auto DrawNumberRow( const InfoOverlayRow &row ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted( row.mLabel.c_str() );
        ImGui::TableNextColumn();

        if ( row.mAccent == InfoOverlayAccent::eNone ) {
            RendererMetricValue( row.mValue.c_str() );
            return;
        }

        const auto &color{ row.mAccent == InfoOverlayAccent::eCpuBound ? kInfoCpuBoundColor : kInfoGpuBoundColor };
        ImGui::PushStyleColor( ImGuiCol_Text, ImVec4{ color.x, color.y, color.z, color.w } );
        RendererMetricValue( row.mValue.c_str() );
        ImGui::PopStyleColor();
    }

    // The numbers of the info overlay.
    auto StatsPanel::DrawRendererNumbers() -> void {
        const auto *measured{ GetMeasuredRenderer( *mState ) };

        if ( !measured ) {
            return;
        }

        using Style = InfoOverlayRowStyle;
        bool isTableOpen{};
        u32 section{};

        const auto closeTable{ [&isTableOpen] {
            if ( isTableOpen ) {
                EndNumberTable();
                isTableOpen = false;
            }
        } };

        for ( const auto &row: GetDiagnostics( *measured ).GetStatisticsRows() ) {
            switch ( row.mStyle ) {
                case Style::eTitle:
                case Style::eHeading:
                    closeTable();
                    ImGui::SeparatorText( row.mLabel.c_str() );
                    break;
                case Style::eSubtitle:
                case Style::eNote:
                    closeTable();
                    ImGui::TextDisabled( "%s", row.mLabel.c_str() );
                    break;
                case Style::eRule:
                    closeTable();
                    break;
                case Style::eRow:
                    if ( !isTableOpen ) {
                        isTableOpen = BeginRendererRows( string::Format( "##Statistics{}", section++ ).c_str() );
                    }

                    if ( isTableOpen ) {
                        DrawNumberRow( row );
                    }

                    break;
            }
        }

        closeTable();
    }

    auto StatsPanel::DrawSystem() -> void {
        if ( !BeginRendererRows( "System" ) ) {
            return;
        }

        const auto &unavailable{ MKT_LOC( "stats_unavailable" ) };
        RendererMetricRow( MKT_LOC( "stats_cpu" ).c_str(), mSystem.mCpu.empty() ? unavailable.c_str() : mSystem.mCpu.c_str() );
        RendererMetricRow( MKT_LOC( "stats_gpu" ).c_str(), mSystem.mGpu.empty() ? unavailable.c_str() : mSystem.mGpu.c_str() );
        RendererMetricRow( MKT_LOC( "stats_graphics_api" ).c_str(), mSystem.mApi.c_str() );
        RendererMetricRow( MKT_LOC( "stats_cpu_usage_whole_system" ).c_str(), string::Format( "{:.1f} %", mSystem.mCpuPercent ).c_str() );
        RendererMetricRow( MKT_LOC( "stats_uptime" ).c_str(), TimeService::Get()->ToString( mSystem.mUptime ).c_str() );
        RendererMetricRow( MKT_LOC( "stats_gpu_submissions" ).c_str(), string::Format( "{}", mSystem.mSubmissions ).c_str(), MKT_LOC( "stats_gpu_submissions_help" ).c_str() );
        RendererMetricRow( MKT_LOC( "stats_gpu_objects_waiting" ).c_str(), string::Format( "{}", mSystem.mWaitingObjects ).c_str(), MKT_LOC( "stats_gpu_objects_waiting_help" ).c_str() );

        if ( mSystem.mShaderTextureCapacity ) {
            RendererMetricRow( MKT_LOC( "stats_gpu_descriptors" ).c_str(), string::Format( "{} / {}", mSystem.mShaderTextures, mSystem.mShaderTextureCapacity ).c_str(),
                MKT_LOC( "stats_gpu_descriptors_help" ).c_str() );
        }

        EndNumberTable();
    }

    // =================================================
    // Streaming

    // A part of the GPU Device's memory with a limit.
    static auto DrawBudget( const cstr nameKey, const u64 used, const u64 limit, const eastl::string &note, const cstr helpKey ) -> void {
        const auto value{ FormatText( "stats_used_of", FormatMemory( used ), FormatMemory( limit ) ) };
        ImGui::TextUnformatted( MKT_LOC( nameKey ).c_str() );
        imgui::widget::TooltipText( MKT_LOC( helpKey ) );
        ImGui::SameLine();
        RendererMetricValue( value.c_str() );
        DrawBar( limit ? static_cast<f32>( static_cast<f64>( used ) / static_cast<f64>( limit ) ) : 0.0f, ImGui::GetFontSize() * kBudgetBarHeight,
            imgui::GetColorU32( imgui::ThemeColor::eAccent ) );
        ImGui::TextDisabled( "%s", note.c_str() );
        ImGui::Spacing();
    }

    auto StatsPanel::DrawStreaming() -> void {
        const auto &textures{ mStreaming.mTextures };
        const auto &clusters{ mStreaming.mClusters };

        if ( textures.mTextures > 0 ) {
            DrawBudget( "stats_streamed_textures", textures.mTextureBytes, textures.mTextureBudgetBytes, FormatText( "stats_textures_wanted", FormatMemory( textures.mWantedBytes ) ),
                "stats_streamed_textures_help" );
        }

        if ( clusters.mPoolBytes > 0 ) {
            DrawBudget( "stats_clusters", clusters.mUsedBytes, clusters.mPoolBytes, FormatText( "stats_clusters_note", FormatMemory( clusters.mTotalBytes ) ), "stats_clusters_help" );
        }

        if ( mStreaming.mRayClusterBytes > 0 ) {
            DrawBudget( "stats_ray_clusters", mStreaming.mRayClusterBytes, mStreaming.mRayClusterLimit, MKT_LOC( "stats_ray_clusters_note" ), "stats_ray_clusters_help" );
        }

        if ( BeginRendererRows( "StreamingNumbers" ) ) {
            RendererMetricRow( MKT_LOC( "stats_streaming_queued" ).c_str(), string::Format( "{}", mStreaming.mQueued ).c_str() );
            RendererMetricRow( MKT_LOC( "stats_streaming_loading" ).c_str(), string::Format( "{}", mStreaming.mLoading ).c_str() );
            RendererMetricRow( MKT_LOC( "stats_assets_evicted_from_cache" ).c_str(), string::Format( "{}", mStreaming.mEvicted ).c_str() );

            if ( textures.mTextures > 0 ) {
                RendererMetricRow( MKT_LOC( "stats_textures_waiting" ).c_str(), string::Format( "{}", textures.mWaiting ).c_str(), MKT_LOC( "stats_textures_waiting_help" ).c_str() );
                RendererMetricRow( MKT_LOC( "stats_largest_texture" ).c_str(), string::Format( "{}", textures.mLargestSize ).c_str(), MKT_LOC( "stats_largest_texture_help" ).c_str() );
            }

            if ( clusters.mGroups > 0 ) {
                RendererMetricRow( MKT_LOC( "stats_cluster_groups" ).c_str(), string::Format( "{} / {}", FormatCount( clusters.mResidentGroups ), FormatCount( clusters.mGroups ) ).c_str(),
                    MKT_LOC( "stats_cluster_groups_help" ).c_str() );
                RendererMetricRow( MKT_LOC( "stats_cluster_groups_loading" ).c_str(), string::Format( "{}", clusters.mLoadingGroups ).c_str() );
            }

            RendererMetricRow( MKT_LOC( "stats_streaming_payload_budget" ).c_str(),
                MKT_LOC( mStreaming.mIsOverBudget ? "stats_streaming_over_budget" : "stats_within_budget" ).c_str(),
                MKT_LOC( "stats_exceeded_referenced_assets_remain_resident" ).c_str() );
            EndNumberTable();
        }

        ImGui::Spacing();

        if ( !BeginNumberTable( "StreamingMemory", 3 ) ) {
            return;
        }

        ImGui::TableSetupColumn( MKT_LOC( "stats_models_and_textures" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 2.0f );
        ImGui::TableSetupColumn( MKT_LOC( "memory_pool_main" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( MKT_LOC( "memory_pool_graphics" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        DrawNumberTitles();

        const auto drawRow{ []( const cstr nameKey, const cstr helpKey, const u64 cpu, const u64 gpu ) {
            RendererMetricRow( MKT_LOC( nameKey ).c_str(), FormatMemory( cpu ).c_str(), MKT_LOC( helpKey ).c_str() );
            ImGui::TableNextColumn();
            RendererMetricValue( FormatMemory( gpu ).c_str() );
        } };

        drawRow( "stats_streaming_resident_payload", "stats_logical_cached_model_and_texture_payloads_not_process_residency_excludes", mStreaming.mResidentCpu, mStreaming.mResidentGpu );
        drawRow( "stats_streaming_import_reservations", "stats_estimated_admission_reservations_not_measured_staging_or_driver_allocation_an", mStreaming.mReservedCpu,
            mStreaming.mReservedGpu );
        EndNumberTable();
    }

    // =================================================
    // Scene

    static auto DrawSceneRow( const cstr nameKey, const usize count, const eastl::string &active, const cstr helpKey = nullptr ) -> void {
        RendererMetricRow( MKT_LOC( nameKey ).c_str(), FormatCount( count ).c_str(), helpKey ? MKT_LOC( helpKey ).c_str() : nullptr );
        ImGui::TableNextColumn();
        RendererMetricValue( active.c_str() );
    }

    auto StatsPanel::DrawScene() -> void {
        if ( mScene.mName.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "stats_no_active_scene" ).c_str() );
            return;
        }

        const auto state{ string::Format( "{}, {} x {}", mScene.mState, mScene.mResolution.x, mScene.mResolution.y ) };
        ImGui::TextUnformatted( mScene.mName.c_str() );
        ImGui::SameLine();
        RendererMetricValue( state.c_str() );

        if ( BeginNumberTable( "SceneNumbers", 3 ) ) {
            ImGui::TableSetupColumn( MKT_LOC( "stats_column_what" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 2.5f );
            ImGui::TableSetupColumn( MKT_LOC( "stats_column_in_scene" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 1.2f );
            ImGui::TableSetupColumn( MKT_LOC( "stats_column_details" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 2.0f );
            DrawNumberTitles();

            const auto &grid{ mScene.mLightGrid };
            const auto &binning{ mScene.mDecalBinning };
            DrawSceneRow( "stats_actors", mScene.mActors, {} );
            DrawSceneRow( "stats_meshes", mScene.mMeshes, {} );
            DrawSceneRow( "stats_lights", mScene.mLights, grid.mCapacity > 0 ? FormatText( "stats_most_in_one_place", grid.mMostInCluster ) : eastl::string{}, "stats_light_grid_help" );
            DrawSceneRow( "stats_texts", mScene.mTexts, {} );
            DrawSceneRow( "stats_decals", mScene.mDecals, FormatText( "stats_spawned", mScene.mSpawnedDecals ) );
            DrawSceneRow( "stats_probes", mScene.mProbes, FormatText( "stats_baked", mScene.mSavedProbes ) );
            DrawSceneRow( "stats_rigid_bodies", mScene.mRigidBodies, FormatText( "stats_colliders", mScene.mColliders ) );
            DrawSceneRow( "stats_destructible_actors", mScene.mDestructibles, FormatText( "stats_loose_pieces", mScene.mLoosePieces ) );
            DrawSceneRow( "stats_audio_sources", mScene.mAudioSources, FormatText( "stats_audio_playing", mScene.mPlayingAudio ) );

            if ( binning.mValid ) {
                DrawSceneRow( "stats_decals_drawn", binning.mDecals, FormatText( "stats_most_in_one_place", binning.mMostInCluster ), "stats_decal_clusters_help" );
            }

            EndNumberTable();
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "stats_component_counts_include_inactive_entities" ).c_str() );
        ImGui::Spacing();

        // Lists of the renderer that can run full.
        const auto &surfaces{ mScene.mSurfaces };

        if ( ( mScene.mLightGrid.mCapacity > 0 || surfaces.mLayerCapacity > 0 ) && BeginRendererRows( "SceneRoom" ) ) {
            if ( mScene.mLightGrid.mCapacity > 0 ) {
                RendererMetricRow( MKT_LOC( "stats_light_grid_room" ).c_str(), string::Format( "{} / {}", FormatCount( mScene.mLightGrid.mNeeded ), FormatCount( mScene.mLightGrid.mCapacity ) ).c_str(),
                    MKT_LOC( "stats_light_grid_help" ).c_str() );
            }

            if ( surfaces.mLayerCapacity > 0 ) {
                RendererMetricRow( MKT_LOC( "stats_layered_pixels" ).c_str(), string::Format( "{} / {}", FormatCount( surfaces.mLayeredPixels ), FormatCount( surfaces.mLayerCapacity ) ).c_str(),
                    MKT_LOC( "stats_layered_pixels_help" ).c_str() );
            }

            EndNumberTable();
        }
    }

}// namespace mikoto::editor
