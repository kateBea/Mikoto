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
#include <EASTL/sort.h>
#include <EASTL/span.h>

#include <imgui.h>

#include <implot.h>

#include <Logging/Logger.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/TimeService.hh>

#include <Filesystem/FileSystem.hh>

#include <Text/LocalizationService.hh>

#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/Utility.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/GpuProfilerPanel.hh>

#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {
    using namespace core;
    using namespace renderer;
    using namespace renderer::rhi;

    // Numbers that change every frame are unreadable.
    static constexpr f64 kRefreshSeconds{ .25 };
    static constexpr u32 kFrameCounts[]{ 1, 16, 64, 128, GpuProfiler::kHistoryFrames };

    // Differences below this are noise.
    static constexpr f64 kNoiseMilliseconds{ .01 };
    static constexpr f64 kMillisecondsPerSecond{ 1000.0 };

    static constexpr f32 kHistoryHeight{ 130.0f };
    static constexpr f32 kDetailsHeight{ 170.0f };
    static constexpr f32 kViewWidth{ 160.0f };

    // Time line.
    static constexpr f32 kRulerSpacing{ 90.0f };
    static constexpr f32 kZoomStep{ 1.2f };
    static constexpr f64 kShortestRange{ .005 };// Milliseconds.
    static constexpr f32 kNarrowestLabel{ 24.0f };
    static constexpr f32 kScopeAlpha{ .85f };
    static constexpr f32 kOtherViewAlpha{ .25f };
    static constexpr f32 kScopeRounding{ 2.0f };

    MKT_NODISCARD static auto GetProfiler() -> GpuProfiler & {
        return RenderSystem::Get()->GetContext()->GetGpuProfiler();
    }

    MKT_NODISCARD static auto GetGroupColor( const eastl::string_view group, const f32 alpha ) -> ImU32 {
        const auto color{ GetGpuGroupColor( group ) };
        return ImGui::GetColorU32( ImVec4{ color.r, color.g, color.b, alpha } );
    }

    static auto DrawText( const eastl::string_view text ) -> void {
        ImGui::TextUnformatted( text.data(), text.data() + text.size() );
    }

    /** Fills the next cell with a number, its end at the cell's right side. */
    static auto DrawNumber( const eastl::string &text ) -> void {
        ImGui::TableNextColumn();
        const auto space{ ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize( text.c_str() ).x };
        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + glm::max( space, 0.0f ) );
        ImGui::TextUnformatted( text.c_str() );
    }

    MKT_NODISCARD static auto GetFrameDepth( const GpuFrameCapture &frame, const GpuScope &scope ) -> u32 {
        u32 depth{};

        for ( auto parent{ scope.mParent }; parent != GpuScope::kNoParent; parent = frame.mScopes[parent].mParent ) {
            ++depth;
        }

        return depth;
    }

    // Parts of a pass have no group of their own.
    MKT_NODISCARD static auto GetFrameGroup( const GpuFrameCapture &frame, const GpuScope &scope ) -> eastl::string_view {
        const auto *outer{ &scope };

        while ( outer->mParent != GpuScope::kNoParent ) {
            outer = &frame.mScopes[outer->mParent];
        }

        return outer->mGroup;
    }

    /** The steps a ruler can have are 1, 2 and 5 of any power of ten. */
    MKT_NODISCARD static auto GetRulerStep( const f64 smallest ) -> f64 {
        const auto power{ std::pow( 10.0, std::floor( std::log10( smallest ) ) ) };

        for ( const auto factor: { 1.0, 2.0, 5.0 } ) {
            if ( power * factor >= smallest ) {
                return power * factor;
            }
        }

        return power * 10.0;
    }

    GpuProfilerPanel::GpuProfilerPanel( const GpuProfilerPanelCreateInfo &info )
        : Panel{ "GPU Profiler", "Panel", info.mGroup, info.mIsToggleable },
          mGpuDevice{ info.mGpuDevice } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_SPEED, mPanelName );
        mPanelIsVisible = false;
    }

    // =================================================
    // Data
    // =================================================

    auto GpuProfilerPanel::GetFrames() const -> eastl::vector<const GpuFrameCapture *> {
        if ( !mIsPaused ) {
            return GetNewestGpuCaptures( GetProfiler(), GpuProfiler::kHistoryFrames );
        }

        eastl::vector<const GpuFrameCapture *> frames{};

        for ( const auto &frame: mDocument.mFrames ) {
            frames.push_back( &frame );
        }

        return frames;
    }

    auto GpuProfilerPanel::Pause() -> void {
        mDocument = {
            .mDevice = eastl::string{ mGpuDevice->GetDeviceName() },
            .mGraphicsApi = GetGraphicsApiName( RenderSystem::Get()->GetActiveGraphicsApi() ),
        };

        for ( const auto *frame: GetNewestGpuCaptures( GetProfiler(), GpuProfiler::kHistoryFrames ) ) {
            mDocument.mFrames.push_back( *frame );
        }

        mIsPaused = true;
        mIsOutdated = true;
    }

    auto GpuProfilerPanel::Resume() -> void {
        mDocument = {};
        mFrameAge = 0;
        mIsPaused = false;
        mIsOutdated = true;
    }

    auto GpuProfilerPanel::Refresh() -> void {
        const auto now{ TimeService::Get()->GetTime() };

        if ( !mIsOutdated && ( mIsPaused || now - mRefreshTime < kRefreshSeconds ) ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        auto frames{ GetFrames() };
        mRefreshTime = now;
        mIsOutdated = false;

        if ( frames.empty() ) {
            mFrame = {};
            mSummary = {};
            return;
        }

        mFrameAge = glm::min( mFrameAge, static_cast<u32>( frames.size() ) - 1 );
        mFrame = *frames[mFrameAge];

        // From the frame that is shown backwards.
        const auto count{ glm::min<usize>( mFrameCount, frames.size() - mFrameAge ) };
        mSummary = SummarizeGpuProfile( { frames.data() + mFrameAge, count }, mView );
    }

    // =================================================
    // Window
    // =================================================

    auto GpuProfilerPanel::OnRender( f32 ) -> void {
        if ( !mPanelIsVisible ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        ImGui::SetNextWindowSize( { 860, 760 }, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );

        if ( !mIsPaused ) {
            GetProfiler().Request( GpuDetail::ePasses );

            if ( mWantsCounters ) {
                GetProfiler().Request( GpuDetail::eCounters );
            }
        }

        Refresh();
        DrawToolbar();

        // A file can be looked at anywhere.
        if ( !mIsPaused && !GetProfiler().IsSupported() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "gpu_profiler_unsupported" ).c_str() );
            DrawCapabilities();
            ImGui::End();
            return;
        }

        if ( mSummary.mFrameCount == 0 ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "gpu_profiler_no_frames" ).c_str() );
            ImGui::End();
            return;
        }

        DrawSummary();
        DrawHistory();

        if ( ImGui::BeginTabBar( "##GpuProfilerViews" ) ) {
            if ( ImGui::BeginTabItem( imgui::widget::LocalizedLabel( "gpu_profiler_passes" ).c_str() ) ) {
                DrawPasses();
                DrawDetails();
                ImGui::EndTabItem();
            }

            if ( ImGui::BeginTabItem( imgui::widget::LocalizedLabel( "gpu_profiler_timeline" ).c_str() ) ) {
                DrawTimeline();
                DrawDetails();
                ImGui::EndTabItem();
            }

            if ( ImGui::BeginTabItem( imgui::widget::LocalizedLabel( "gpu_profiler_queries" ).c_str() ) ) {
                DrawCapabilities();
                ImGui::EndTabItem();
            }

            ImGui::EndTabBar();
        }

        ImGui::End();
    }

    auto GpuProfilerPanel::DrawToolbar() -> void {
        const ImVec2 size{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };

        if ( imgui::widget::IconButton( "##Pause", mIsPaused ? ICON_MD_PLAY_ARROW : ICON_MD_PAUSE, size ) ) {
            mIsPaused ? Resume() : Pause();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( mIsPaused ? "gpu_profiler_resume" : "gpu_profiler_pause" ).c_str() );
        ImGui::SameLine();

        // The view whose passes are summed up.
        const auto *view{ mFrame.FindView( mView ) };
        const auto allViews{ MKT_LOC( "gpu_profiler_all_views" ) };
        const eastl::string preview{ view ? view->mName : eastl::string_view{ allViews } };
        ImGui::SetNextItemWidth( kViewWidth );

        if ( ImGui::BeginCombo( "##View", preview.c_str() ) ) {
            if ( ImGui::Selectable( allViews.c_str(), mView == GpuView::kNone ) ) {
                mView = GpuView::kNone;
                mIsOutdated = true;
            }

            for ( const auto &candidate: mFrame.mViews ) {
                ImGui::PushID( static_cast<int>( candidate.mID ) );

                if ( ImGui::Selectable( eastl::string{ candidate.mName }.c_str(), candidate.mID == mView ) ) {
                    mView = candidate.mID;
                    mIsOutdated = true;
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "gpu_profiler_view_help" ).c_str() );
        ImGui::SameLine();

        const auto frames{ MKT_LOC( "gpu_profiler_frames" ) };
        ImGui::SetNextItemWidth( kViewWidth );

        if ( ImGui::BeginCombo( "##Frames", string::Format( fmt::runtime( frames.c_str() ), mFrameCount ).c_str() ) ) {
            for ( const auto count: kFrameCounts ) {
                if ( ImGui::Selectable( string::Format( fmt::runtime( frames.c_str() ), count ).c_str(), count == mFrameCount ) ) {
                    mFrameCount = count;
                    mIsOutdated = true;
                }
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "gpu_profiler_frames_help" ).c_str() );
        ImGui::SameLine();

        if ( imgui::widget::ToggleIconButton( "##Pin", ICON_MDI_PIN, mPinned.has_value(), size ) ) {
            if ( mPinned ) {
                mPinned.reset();
            }
            else {
                mPinned = mSummary;
            }
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( mPinned ? "gpu_profiler_unpin" : "gpu_profiler_pin" ).c_str() );
        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##Copy", ICON_MD_CONTENT_COPY, size ) ) {
            ImGui::SetClipboardText( FormatGpuProfile( mSummary ).c_str() );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "gpu_profiler_copy" ).c_str() );
        ImGui::SameLine();

        const auto fileType{ MKT_LOC( "gpu_profiler_file" ) };
        const eastl::string extension{ kGpuProfileExtension };

        if ( imgui::widget::IconButton( "##Save", ICON_MD_SAVE, size ) ) {
            // The dialog waits; the frames stay those that were on screen.
            const bool wasPaused{ mIsPaused };

            if ( !wasPaused ) {
                Pause();
            }

            const auto path{ filesystem::SaveFileDialog( "GpuProfile.mktgpu", { { fileType.c_str(), extension.c_str() } } ) };

            if ( !path.IsEmpty() && !SaveGpuProfile( path, mDocument ) ) {
                MKT_CORE_LOGGER_ERROR( "GPU profile {} could not be written", path.GetC_Str() );
            }

            if ( !wasPaused ) {
                Resume();
            }
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "gpu_profiler_save" ).c_str() );
        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##Open", ICON_MD_FOLDER_OPEN, size ) ) {
            const auto path{ filesystem::OpenFileDialog( { { fileType.c_str(), extension.c_str() } } ) };

            if ( auto document{ path.IsEmpty() ? eastl::nullopt : LoadGpuProfile( path ) } ) {
                mDocument = eastl::move( *document );
                mView = GpuView::kNone;
                mFrameAge = 0;
                mIsPaused = true;
                mIsOutdated = true;
            }
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "gpu_profiler_open" ).c_str() );
        ImGui::SameLine();

        ( void )DrawInlineSwitch( MKT_LOC( "gpu_profiler_counters" ), mWantsCounters );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "gpu_profiler_counters_help" ).c_str() );

        const auto &device{ mIsPaused ? mDocument.mDevice : eastl::string{ mGpuDevice->GetDeviceName() } };
        const auto *api{ mIsPaused ? mDocument.mGraphicsApi.c_str() : GetGraphicsApiName( RenderSystem::Get()->GetActiveGraphicsApi() ) };
        ImGui::TextDisabled( "%s · %s", device.c_str(), api );
    }

    auto GpuProfilerPanel::DrawSummary() -> void {
        const auto budget{ TimeService::Get()->GetFrameBudget() };

        const auto draw{ [&]( const cstr key, const GpuTiming &timing, const GpuTiming *pinned, const bool isFrame ) {
            ImGui::TableNextColumn();
            ImGui::TextDisabled( "%s", MKT_LOC( key ).c_str() );

            if ( isFrame && timing.mMedian > budget ) {
                ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eWarning ), "%.2f ms", timing.mMedian );
            }
            else {
                ImGui::Text( "%.2f ms", timing.mMedian );
            }

            if ( pinned ) {
                ImGui::SameLine();
                ImGui::TextDisabled( "%+.2f", timing.mMedian - pinned->mMedian );
            }
        } };

        if ( ImGui::BeginTable( "##Summary", 5, ImGuiTableFlags_SizingStretchSame ) ) {
            const auto graphics{ static_cast<usize>( GpuQueue::eGraphics ) };
            const auto compute{ static_cast<usize>( GpuQueue::eCompute ) };

            ImGui::TableNextRow();
            draw( "gpu_profiler_frame", mSummary.mFrame, mPinned ? &mPinned->mFrame : nullptr, true );

            ImGui::TableNextColumn();
            ImGui::TextDisabled( "%s", MKT_LOC( "renderer_info_budget" ).c_str() );
            ImGui::Text( "%.2f ms (%.0f Hz)", budget, kMillisecondsPerSecond / budget );

            draw( "gpu_profiler_graphics", mSummary.mBusy[graphics], mPinned ? &mPinned->mBusy[graphics] : nullptr, false );
            draw( "gpu_profiler_compute", mSummary.mBusy[compute], mPinned ? &mPinned->mBusy[compute] : nullptr, false );
            draw( "gpu_profiler_overlap", mSummary.mOverlap, mPinned ? &mPinned->mOverlap : nullptr, false );
            ImGui::EndTable();
        }
    }

    auto GpuProfilerPanel::DrawHistory() -> void {
        struct Series {
            const eastl::vector<const GpuFrameCapture *> *mFrames{};
            i32 mQueue{ -1 }; /**< The whole frame when negative. */
        };

        const auto frames{ GetFrames() };
        const auto count{ static_cast<i32>( frames.size() ) };
        const auto budget{ TimeService::Get()->GetFrameBudget() };
        f64 highest{ budget };

        for ( const auto *frame: frames ) {
            highest = glm::max( highest, frame->mMilliseconds );
        }

        static constexpr auto kPlotFlags{ ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText };

        if ( !ImPlot::BeginPlot( "##History", { -1.0f, kHistoryHeight }, kPlotFlags ) ) {
            return;
        }

        // The oldest frame on the left; a click shows one.
        ImPlot::SetupAxes( nullptr, "ms", ImPlotAxisFlags_NoDecorations | ImPlotAxisFlags_Lock, ImPlotAxisFlags_Lock );
        ImPlot::SetupAxisLimits( ImAxis_X1, 1.0 - GpuProfiler::kHistoryFrames, 0.0, ImPlotCond_Always );
        ImPlot::SetupAxisLimits( ImAxis_Y1, 0.0, highest * 1.1, ImPlotCond_Always );
        ImPlot::SetupLegend( ImPlotLocation_NorthWest, ImPlotLegendFlags_Horizontal );

        const auto plot{ [&]( const cstr key, Series series ) {
            ImPlot::PlotLineG( MKT_LOC( key ).c_str(), []( const int index, void *data ) -> ImPlotPoint {
                const auto &source{ *static_cast<const Series *>( data ) };
                const auto &frame{ *( *source.mFrames )[static_cast<usize>( index )] };
                return { -static_cast<f64>( index ), source.mQueue < 0 ? frame.mMilliseconds : frame.mBusy[static_cast<usize>( source.mQueue )] };
            }, &series, count );
        } };

        plot( "gpu_profiler_frame", { .mFrames = &frames } );
        plot( "gpu_profiler_graphics", { .mFrames = &frames, .mQueue = static_cast<i32>( GpuQueue::eGraphics ) } );
        plot( "gpu_profiler_compute", { .mFrames = &frames, .mQueue = static_cast<i32>( GpuQueue::eCompute ) } );

        const auto drawLine{ [&]( const ImPlotPoint &begin, const ImPlotPoint &end, const imgui::ThemeColor color ) {
            ImPlot::GetPlotDrawList()->AddLine( ImPlot::PlotToPixels( begin ), ImPlot::PlotToPixels( end ), ImGui::GetColorU32( imgui::GetColor( color ) ) );
        } };

        ImPlot::PushPlotClipRect();
        drawLine( { 1.0 - GpuProfiler::kHistoryFrames, budget }, { 0.0, budget }, imgui::ThemeColor::eWarning );

        if ( mIsPaused ) {
            const auto shown{ -static_cast<f64>( mFrameAge ) };
            drawLine( { shown, 0.0 }, { shown, highest * 1.1 }, imgui::ThemeColor::eTimelinePlayhead );
        }

        ImPlot::PopPlotClipRect();

        if ( count > 0 && ImPlot::IsPlotHovered() ) {
            const auto age{ glm::clamp( static_cast<i32>( std::lround( -ImPlot::GetPlotMousePos().x ) ), 0, count - 1 ) };
            ImGui::SetTooltip( "%.2f ms", frames[static_cast<usize>( age )]->mMilliseconds );

            if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                if ( !mIsPaused ) {
                    Pause();
                }

                mFrameAge = static_cast<u32>( age );
                mIsOutdated = true;
            }
        }

        ImPlot::EndPlot();
    }

    // =================================================
    // Passes
    // =================================================

    auto GpuProfilerPanel::DrawTimes( const GpuTiming &timing, const GpuTiming *pinned ) const -> void {
        DrawNumber( string::Format( "{:.3f}", timing.mMedian ) );
        DrawNumber( string::Format( "{:.3f}", timing.mSlow ) );
        DrawNumber( string::Format( "{:.3f}", timing.mWorst ) );
        DrawNumber( string::Format( "{:.1f} %", mSummary.mFrame.mMedian > 0.0 ? timing.mMedian / mSummary.mFrame.mMedian * 100.0 : 0.0 ) );

        if ( !mPinned ) {
            return;
        }

        // What was not there cost nothing.
        const auto before{ pinned ? pinned->mMedian : 0.0 };
        const auto difference{ timing.mMedian - before };
        DrawNumber( string::Format( "{:.3f}", before ) );

        const bool isNoise{ glm::abs( difference ) < kNoiseMilliseconds };
        const auto color{ difference > 0.0 ? imgui::ThemeColor::eWarning : imgui::ThemeColor::eSuccess };
        ImGui::PushStyleColor( ImGuiCol_Text, isNoise ? ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) : imgui::GetColor( color ) );
        DrawNumber( string::Format( "{:+.3f}", difference ) );
        ImGui::PopStyleColor();
    }

    auto GpuProfilerPanel::DrawGroupRow( const GpuGroupSummary &group ) -> void {
        const GpuGroupSummary *pinned{};

        if ( mPinned ) {
            const auto found{ eastl::find_if( mPinned->mGroups.begin(), mPinned->mGroups.end(), [&]( const GpuGroupSummary &candidate ) {
                return candidate.mName == group.mName && candidate.mQueue == group.mQueue;
            } ) };
            pinned = found != mPinned->mGroups.end() ? found : nullptr;
        }

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID( static_cast<int>( group.mQueue ) );
        ImGui::PushID( group.mName.data(), group.mName.data() + group.mName.size() );
        ImGui::PushStyleColor( ImGuiCol_Text, GetGroupColor( group.mName, 1.0f ) );
        ImGui::TextUnformatted( ICON_MD_LENS );
        ImGui::PopStyleColor();
        ImGui::SameLine();
        const bool isOpen{ ImGui::TreeNodeEx( "##Group", ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_DefaultOpen, "%.*s", static_cast<int>( group.mName.size() ), group.mName.data() ) };
        DrawTimes( group.mTiming, pinned ? &pinned->mTiming : nullptr );

        if ( isOpen ) {
            // Parts stay below the pass they lie in: the passes are sorted, each with what follows it.
            eastl::vector<eastl::span<const GpuPassSummary>> passes{};

            for ( usize first{}; first < group.mPasses.size(); ) {
                auto end{ first + 1 };

                while ( end < group.mPasses.size() && group.mPasses[end].mDepth != 0 ) {
                    ++end;
                }

                passes.push_back( { group.mPasses.data() + first, end - first } );
                first = end;
            }

            if ( mOrder != Order::eFrame ) {
                eastl::stable_sort( passes.begin(), passes.end(), [this]( const auto &left, const auto &right ) {
                    const auto &first{ mIsAscending ? left.front() : right.front() };
                    const auto &second{ mIsAscending ? right.front() : left.front() };
                    return mOrder == Order::eName ? first.mName < second.mName : first.mTiming.mMedian < second.mTiming.mMedian;
                } );
            }

            for ( const auto &parts: passes ) {
                for ( const auto &pass: parts ) {
                    const Selection selection{ pass.mName, group.mName, group.mQueue };
                    const auto indentation{ ( static_cast<f32>( pass.mDepth ) + 1.0f ) * ImGui::GetStyle().IndentSpacing };

                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::PushID( &pass );
                    ImGui::Indent( indentation );

                    if ( ImGui::Selectable( eastl::string{ pass.mName }.c_str(), mSelection == selection, ImGuiSelectableFlags_SpanAllColumns ) ) {
                        mSelection = selection;
                    }

                    ImGui::Unindent( indentation );

                    const GpuTiming *before{};

                    if ( pinned ) {
                        const auto found{ eastl::find_if( pinned->mPasses.begin(), pinned->mPasses.end(), [&]( const GpuPassSummary &candidate ) {
                            return candidate.mName == pass.mName && candidate.mDepth == pass.mDepth;
                        } ) };
                        before = found != pinned->mPasses.end() ? &found->mTiming : nullptr;
                    }

                    DrawTimes( pass.mTiming, before );
                    ImGui::PopID();
                }
            }

            ImGui::TreePop();
        }

        ImGui::PopID();
        ImGui::PopID();
    }

    auto GpuProfilerPanel::DrawPasses() -> void {
        static constexpr auto kFlags{ ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_Sortable | ImGuiTableFlags_SortTristate };
        static constexpr auto kNumber{ ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort };
        const auto numberWidth{ ImGui::CalcTextSize( "00000.000" ).x };
        const auto height{ glm::max( ImGui::GetContentRegionAvail().y - kDetailsHeight, ImGui::GetFrameHeight() * 6.0f ) };

        // Compared or not are two tables, so each keeps its own column widths.
        if ( !ImGui::BeginTable( mPinned ? "##PassesCompared" : "##Passes", mPinned ? 7 : 5, kFlags, { 0.0f, height } ) ) {
            return;
        }

        ImGui::TableSetupScrollFreeze( 0, 1 );
        ImGui::TableSetupColumn( MKT_LOC( "gpu_profiler_pass" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( MKT_LOC( "gpu_profiler_median" ).c_str(), ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, numberWidth );
        ImGui::TableSetupColumn( MKT_LOC( "gpu_profiler_slow" ).c_str(), kNumber, numberWidth );
        ImGui::TableSetupColumn( MKT_LOC( "gpu_profiler_worst" ).c_str(), kNumber, numberWidth );
        ImGui::TableSetupColumn( MKT_LOC( "gpu_profiler_share" ).c_str(), kNumber, numberWidth );

        if ( mPinned ) {
            ImGui::TableSetupColumn( MKT_LOC( "gpu_profiler_pinned" ).c_str(), kNumber, numberWidth );
            ImGui::TableSetupColumn( MKT_LOC( "gpu_profiler_difference" ).c_str(), kNumber, numberWidth );
        }

        ImGui::TableHeadersRow();

        if ( const auto *sorting{ ImGui::TableGetSortSpecs() } ) {
            mOrder = sorting->SpecsCount == 0 ? Order::eFrame : sorting->Specs[0].ColumnIndex == 0 ? Order::eName : Order::eTime;
            mIsAscending = sorting->SpecsCount != 0 && sorting->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
        }

        static constexpr cstr kQueueKeys[]{ "gpu_profiler_graphics", "gpu_profiler_compute" };

        for ( usize queue{}; queue < kGpuQueueCount; ++queue ) {
            eastl::vector<const GpuGroupSummary *> groups{};

            for ( const auto &group: mSummary.mGroups ) {
                if ( static_cast<usize>( group.mQueue ) == queue ) {
                    groups.push_back( &group );
                }
            }

            if ( groups.empty() ) {
                continue;
            }

            if ( mOrder != Order::eFrame ) {
                eastl::stable_sort( groups.begin(), groups.end(), [this]( const auto *left, const auto *right ) {
                    const auto *first{ mIsAscending ? left : right };
                    const auto *second{ mIsAscending ? right : left };
                    return mOrder == Order::eName ? first->mName < second->mName : first->mTiming.mMedian < second->mTiming.mMedian;
                } );
            }

            ImGui::TableNextRow( ImGuiTableRowFlags_None );
            ImGui::TableSetBgColor( ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32( ImGuiCol_TableHeaderBg ) );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( MKT_LOC( kQueueKeys[queue] ).c_str() );
            DrawTimes( mSummary.mBusy[queue], mPinned ? &mPinned->mBusy[queue] : nullptr );

            for ( const auto *group: groups ) {
                DrawGroupRow( *group );
            }
        }

        ImGui::EndTable();
    }

    auto GpuProfilerPanel::DrawDetails() -> void {
        if ( !ImGui::BeginChild( "##Details", {}, ImGuiChildFlags_Borders ) ) {
            ImGui::EndChild();
            return;
        }

        const auto matches{ [this]( const GpuScope &scope ) {
            return mSelection && scope.mName == mSelection->mName && scope.mQueue == mSelection->mQueue && GetFrameGroup( mFrame, scope ) == mSelection->mGroup &&
                   ( mView == GpuView::kNone || scope.mView == mView );
        } };
        const auto found{ eastl::find_if( mFrame.mScopes.begin(), mFrame.mScopes.end(), matches ) };

        if ( found == mFrame.mScopes.end() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( mSelection ? "gpu_profiler_not_in_frame" : "gpu_profiler_select" ).c_str() );
            ImGui::EndChild();
            return;
        }

        DrawText( found->mName );
        ImGui::SameLine();
        ImGui::TextDisabled( "%.*s", static_cast<int>( mSelection->mGroup.size() ), mSelection->mGroup.data() );

        if ( ImGui::BeginTable( "##DetailValues", 4, ImGuiTableFlags_SizingStretchProp ) ) {
            const auto draw{ []( const cstr name, const eastl::string &value ) {
                ImGui::TableNextColumn();
                ImGui::TextDisabled( "%s", name );
                ImGui::TableNextColumn();
                ImGui::TextUnformatted( value.c_str() );
            } };
            const auto drawCount{ [&]( const cstr key, const u64 count ) {
                if ( count != 0 ) {
                    draw( MKT_LOC( key ).c_str(), string::Format( "{}", count ) );
                }
            } };

            const auto &commands{ found->mCommands };
            draw( MKT_LOC( "gpu_profiler_time" ).c_str(), string::Format( "{:.3f} ms", found->mMilliseconds ) );
            draw( MKT_LOC( "gpu_profiler_self" ).c_str(), string::Format( "{:.3f} ms", found->mSelf ) );
            draw( MKT_LOC( "gpu_profiler_begin" ).c_str(), string::Format( "{:.3f} ms", found->mBegin ) );
            draw( MKT_LOC( "gpu_profiler_shared" ).c_str(), string::Format( "{:.3f} ms", found->mShared ) );
            drawCount( "gpu_profiler_draws", commands.mDrawCallCount );
            drawCount( "gpu_profiler_indirect_draws", commands.mIndirectDrawCallCount );
            drawCount( "gpu_profiler_dispatches", commands.mDispatchCallCount );
            drawCount( "gpu_profiler_ray_dispatches", commands.mRayDispatchCallCount );
            drawCount( "gpu_profiler_pipelines", commands.mPipelineBindCount );
            drawCount( "gpu_profiler_barriers", commands.mBarriers.mImageCount + commands.mBarriers.mBufferCount + commands.mBarriers.mMemoryCount );

            const auto index{ static_cast<usize>( found - mFrame.mScopes.begin() ) };

            if ( index < mFrame.mCounters.size() ) {
                for ( usize counter{}; counter < mFrame.mCounters[index].size(); ++counter ) {
                    if ( ( mFrame.mCounterMask & ( u64{ 1 } << counter ) ) != 0 && mFrame.mCounters[index][counter] != 0 ) {
                        draw( GetPipelineStatisticName( static_cast<PipelineStatistic>( counter ) ), string::Format( "{}", mFrame.mCounters[index][counter] ) );
                    }
                }
            }

            ImGui::EndTable();
        }

        ImGui::EndChild();
    }

    // =================================================
    // Time line
    // =================================================

    auto GpuProfilerPanel::DrawTimeline() -> void {
        static constexpr cstr kQueueKeys[]{ "gpu_profiler_graphics", "gpu_profiler_compute" };

        const auto length{ glm::max( mFrame.mMilliseconds, kShortestRange ) };

        if ( mTimelineEnd <= mTimelineBegin ) {
            mTimelineBegin = 0.0;
            mTimelineEnd = length;
        }

        // Rows: the ruler, the views, then a heading and the nested scopes of each queue.
        const auto rowHeight{ ImGui::GetTextLineHeightWithSpacing() };
        eastl::array<u32, kGpuQueueCount> depths{};

        for ( const auto &scope: mFrame.mScopes ) {
            auto &depth{ depths[static_cast<usize>( scope.mQueue )] };
            depth = glm::max( depth, GetFrameDepth( mFrame, scope ) + 1 );
        }

        eastl::array<f32, kGpuQueueCount> tops{};
        f32 bottom{ rowHeight * 2.0f };

        for ( usize queue{}; queue < kGpuQueueCount; ++queue ) {
            tops[queue] = bottom;
            bottom += depths[queue] != 0 ? static_cast<f32>( depths[queue] + 1 ) * rowHeight : 0.0f;
        }

        const auto available{ ImGui::GetContentRegionAvail() };
        const auto height{ glm::max( available.y - kDetailsHeight, rowHeight * 6.0f ) };

        if ( !ImGui::BeginChild( "##Timeline", { 0.0f, height }, ImGuiChildFlags_Borders ) ) {
            ImGui::EndChild();
            return;
        }

        const auto origin{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ glm::max( ImGui::GetContentRegionAvail().x, 1.0f ), glm::max( bottom, ImGui::GetContentRegionAvail().y ) };
        ImGui::InvisibleButton( "##Canvas", size );
        ImGui::SetItemKeyOwner( ImGuiKey_MouseWheelY );

        const auto &io{ ImGui::GetIO() };
        const bool isHovered{ ImGui::IsItemHovered() };
        const auto range{ mTimelineEnd - mTimelineBegin };

        // The wheel zooms at the pointer, dragging moves, a double click shows the whole frame.
        if ( isHovered && io.MouseWheel != 0.0f ) {
            const auto pointer{ mTimelineBegin + ( io.MousePos.x - origin.x ) / size.x * range };
            const auto wanted{ glm::clamp( range * std::pow( kZoomStep, -io.MouseWheel ), kShortestRange, length ) };
            mTimelineBegin = pointer - ( pointer - mTimelineBegin ) * wanted / range;
            mTimelineEnd = mTimelineBegin + wanted;
        }

        if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
            mTimelineBegin -= io.MouseDelta.x / size.x * range;
            mTimelineEnd -= io.MouseDelta.x / size.x * range;
        }

        const auto visible{ glm::min( mTimelineEnd - mTimelineBegin, length ) };
        mTimelineBegin = glm::clamp( mTimelineBegin, 0.0, length - visible );
        mTimelineEnd = mTimelineBegin + visible;

        if ( isHovered && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            mTimelineBegin = mTimelineEnd = 0.0;
        }

        const auto toPixel{ [&]( const f64 moment ) {
            return origin.x + static_cast<f32>( ( moment - mTimelineBegin ) / visible ) * size.x;
        } };

        auto &list{ *ImGui::GetWindowDrawList() };
        const auto getColor{ []( const imgui::ThemeColor color ) {
            return ImGui::GetColorU32( imgui::GetColor( color ) );
        } };
        const ImVec2 end{ origin.x + size.x, origin.y + size.y };
        const auto padding{ ImGui::GetStyle().ItemSpacing.y * .5f };

        list.PushClipRect( origin, end, true );
        list.AddRectFilled( origin, end, getColor( imgui::ThemeColor::eTimelineBackground ) );
        list.AddRectFilled( origin, { end.x, origin.y + rowHeight }, getColor( imgui::ThemeColor::eTimelineRuler ) );

        const auto step{ GetRulerStep( visible * kRulerSpacing / size.x ) };

        for ( auto moment{ std::ceil( mTimelineBegin / step ) * step }; moment <= mTimelineEnd; moment += step ) {
            const auto x{ toPixel( moment ) };
            list.AddLine( { x, origin.y }, { x, end.y }, getColor( imgui::ThemeColor::eTimelineLine ) );
            list.AddText( { x + padding * 2.0f, origin.y + padding }, getColor( imgui::ThemeColor::eTimelineText ), string::Format( "{:g} ms", moment ).c_str() );
        }

        // A bar with as much of its name as fits; true when the pointer is over it.
        const auto drawBar{ [&]( const eastl::string_view name, const f64 begin, const f64 milliseconds, const f32 top, const ImU32 color, const bool isSelected ) {
            const ImVec2 minimum{ toPixel( begin ), origin.y + top };
            const ImVec2 maximum{ glm::max( toPixel( begin + milliseconds ), minimum.x + 1.0f ), minimum.y + rowHeight - 1.0f };

            if ( maximum.x < origin.x || minimum.x > end.x ) {
                return false;
            }

            list.AddRectFilled( minimum, maximum, color, kScopeRounding );

            if ( isSelected ) {
                list.AddRect( minimum, maximum, getColor( imgui::ThemeColor::eAccent ), kScopeRounding, 0, 2.0f );
            }

            if ( const auto left{ glm::max( minimum.x, origin.x ) }; maximum.x - left > kNarrowestLabel ) {
                list.PushClipRect( { left, minimum.y }, maximum, true );
                list.AddText( { left + padding * 2.0f, minimum.y + padding }, IM_COL32_BLACK, name.data(), name.data() + name.size() );
                list.PopClipRect();
            }

            return isHovered && ImGui::IsMouseHoveringRect( minimum, maximum );
        } };

        for ( const auto &view: mFrame.mViews ) {
            if ( drawBar( view.mName, view.mBegin, view.mMilliseconds, rowHeight, getColor( imgui::ThemeColor::eTimelineKey ), view.mID == mView ) ) {
                ImGui::SetTooltip( "%s\n%.3f ms", eastl::string{ view.mName }.c_str(), view.mMilliseconds );
            }
        }

        for ( usize queue{}; queue < kGpuQueueCount; ++queue ) {
            if ( depths[queue] != 0 ) {
                list.AddText( { origin.x + padding * 2.0f, origin.y + tops[queue] + padding }, getColor( imgui::ThemeColor::eTimelineText ), MKT_LOC( kQueueKeys[queue] ).c_str() );
            }
        }

        for ( const auto &scope: mFrame.mScopes ) {
            const auto group{ GetFrameGroup( mFrame, scope ) };
            const Selection selection{ scope.mName, group, scope.mQueue };
            const bool isShown{ mView == GpuView::kNone || scope.mView == mView };
            const auto top{ tops[static_cast<usize>( scope.mQueue )] + static_cast<f32>( GetFrameDepth( mFrame, scope ) + 1 ) * rowHeight };

            if ( drawBar( scope.mName, scope.mBegin, scope.mMilliseconds, top, GetGroupColor( group, isShown ? kScopeAlpha : kOtherViewAlpha ), mSelection == selection ) ) {
                ImGui::SetTooltip( "%s\n%s\n%.3f ms", eastl::string{ scope.mName }.c_str(), eastl::string{ group }.c_str(), scope.mMilliseconds );

                if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                    mSelection = selection;
                }
            }
        }

        list.PopClipRect();
        ImGui::EndChild();
    }

    // =================================================
    // Queries
    // =================================================

    auto GpuProfilerPanel::DrawCapabilities() const -> void {
        static constexpr QueueType kQueues[]{ QueueType::eGraphics, QueueType::eCompute };

        ImGui::TextWrapped( "%s", MKT_LOC( "gpu_profiler_queries_help" ).c_str() );

        if ( !ImGui::BeginTable( "##Queries", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable ) ) {
            return;
        }

        ImGui::TableSetupColumn( MKT_LOC( "gpu_profiler_query" ).c_str() );
        ImGui::TableSetupColumn( MKT_LOC( "gpu_profiler_graphics" ).c_str() );
        ImGui::TableSetupColumn( MKT_LOC( "gpu_profiler_compute" ).c_str() );
        ImGui::TableHeadersRow();

        for ( u32 index{}; index < static_cast<u32>( QueryType::eCount ); ++index ) {
            const auto type{ static_cast<QueryType>( index ) };
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( GetQueryTypeName( type ) );

            for ( const auto queue: kQueues ) {
                const auto capabilities{ mGpuDevice->GetQueryCapabilities( type, queue ) };
                ImGui::TableNextColumn();

                if ( !capabilities.mSupported ) {
                    ImGui::TextDisabled( "%s", capabilities.mReason );
                }
                else if ( type == QueryType::eTimestamp ) {
                    ImGui::Text( "%.2f ns · %u bit", capabilities.mTimestampPeriodNs, capabilities.mTimestampValidBits );
                }
                else {
                    ImGui::TextUnformatted( MKT_LOC( "gpu_profiler_available" ).c_str() );
                }
            }
        }

        ImGui::EndTable();
    }
}// namespace mikoto::editor
