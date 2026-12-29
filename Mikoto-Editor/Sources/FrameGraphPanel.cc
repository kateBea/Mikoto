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

#include <fmt/format.h>

#include <nlohmann/json.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/bit.h>
#include <EASTL/sort.h>

#include <Application/EditorState.hh>
#include <Application/PartColors.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Diagnostics/MemoryOwners.hh>

#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Logging/Logger.hh>

#include <Math/Math.hh>

#include <Panels/FrameGraphPanel.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/GpuProfiler.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

// The window of the frame graph, and the data that it shows.

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr u32 kNone{ FGSnapshotResource::kNone };

    // In font sizes.
    static constexpr f32 kSidebarWidth{ 18.0f };
    static constexpr f32 kDetailsWidth{ 26.0f };
    static constexpr f32 kLeastDetailsWidth{ 16.0f };
    static constexpr f32 kLeastContentWidth{ 20.0f };
    static constexpr f32 kLeastSourceHeight{ 14.0f };
    static constexpr f32 kLeastListHeight{ 10.0f };
    static constexpr f32 kStripPadding{ 0.6f };

    static constexpr f32 kLine{ 1.0f };
    static constexpr f32 kSplitterWidth{ 4.0f };
    static constexpr float3 kQuietKind{ 0.55f, 0.58f, 0.62f };

    // Some passes run only in every other frame. They stay, or everything would come and go.
    static constexpr f64 kRecentTime{ 3.0 };// Seconds.
    static constexpr f64 kSmoothing{ 0.1 }; /**< how much a new frame counts */

    FrameGraphPanel::FrameGraphPanel( const FrameGraphPanelCreateInfo &info )
        : Panel{ "Frame Graph", "Frame Graph", info.mGroup, info.mIsToggleable },
          mState{ info.mState },
          mDetailsWidth{ kDetailsWidth } {
        mPanelIsVisible = false;
        mSource.SetLanguage( imgui::TextLanguage::eCpp );
        mSource.SetReadOnly( true );
        mSource.SetShowWhitespaces( false );
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_ACCOUNT_TREE, mPanelName );
    }

    auto FrameGraphPanel::ShowPass( const eastl::string_view name ) -> void {
        SetVisible( true );
        ImGui::SetWindowFocus( GetHeaderName().data() );
        mWantedPass = name;
        mTab = Tab::eGraph;
        mIsHeld = false;
    }

    // =================================================
    // The data

    auto FrameGraphPanel::Update() -> void {
        MKT_BEGIN_PROFILER();

        // Graphs that didn't run for this many frames count as idle.
        static constexpr u64 kIdleFrames{ 2 };

        // The plan may change with every frame.
        static constexpr f64 kSnapshotInterval{ 0.25 };// Seconds.

        auto &system{ RenderSystem::Get() };
        auto &profiler{ system->GetContext()->GetGpuProfiler() };
        profiler.Request( GpuDetail::ePasses );

        if ( mIsHeld ) {
            return;
        }

        const auto previousName{ mShownName };
        const FrameGraph *shown{};
        const FrameGraph *sameName{};
        const FrameGraph *withWantedPass{};
        mEntries.clear();

        system->GetFrameGraphs().ForEach( [&]( const FrameGraph &graph ) {
            const eastl::string_view name{ graph.GetGpuProfiler() ? profiler.GetViewName( graph.GetGpuView() ) : eastl::string_view{} };
            const bool isIdle{ graph.GetLastFrame() + kIdleFrames < system->GetFrameIndex() };
            auto entryName{ name.empty() ? MKT_LOC( "frame_graph_unnamed" ) : eastl::string{ name } };
            const bool isRepeated{ eastl::any_of( mEntries.begin(), mEntries.end(), [&]( const Entry &other ) { return other.mName == entryName; } ) };
            mEntries.push_back( {
                .mGraph = MKT_ADDRESSOF( graph ),
                .mName = eastl::move( entryName ),
                .mGpuView = graph.GetGpuView(),
                .mMilliseconds = isIdle || name.empty() ? 0.0 : profiler.GetViewMilliseconds( graph.GetGpuView() ),
                .mIsRepeated = isRepeated,
            } );

            shown = MKT_ADDRESSOF( graph ) == mShown ? mShown : shown;
            sameName = !sameName && !previousName.empty() && mEntries.back().mName == previousName ? MKT_ADDRESSOF( graph ) : sameName;

            // Several graphs may have it: the one that is shown comes first.
            if ( const bool isFirst{ !withWantedPass || MKT_ADDRESSOF( graph ) == mShown }; isFirst && !mWantedPass.empty() && graph.IsPassPresent( mWantedPass ) ) {
                withWantedPass = MKT_ADDRESSOF( graph );
            }
        } );

        // The most expensive one to begin with: that is the scene's.
        if ( const auto costliest{ eastl::max_element( mEntries.begin(), mEntries.end(), []( const Entry &left, const Entry &right ) { return left.mMilliseconds < right.mMilliseconds; } ) };
            costliest != mEntries.end() ) {
            shown = withWantedPass ? withWantedPass : shown ? shown : sameName ? sameName : costliest->mGraph;
        }

        const bool isAnother{ shown != mShown };
        mShown = shown;

        // Again under the lock, so that the graph can't go away while it is read.
        system->GetFrameGraphs().ForEach( [&]( const FrameGraph &graph ) {
            if ( MKT_ADDRESSOF( graph ) != mShown ) {
                return;
            }

            if ( isAnother ) {
                mLastRuns.clear();
            }

            if ( isAnother || ( graph.GetRevision() != mRevision && ImGui::GetTime() - mSnapshotTime > kSnapshotInterval ) ) {
                TakeSnapshot( graph );
            }

            UpdateNumbers( graph );
        } );

        const auto entry{ eastl::find_if( mEntries.begin(), mEntries.end(), [this]( const Entry &candidate ) { return candidate.mGraph == mShown; } ) };

        if ( entry != mEntries.end() ) {
            mFits |= isAnother && entry->mName != previousName;
            mShownName = entry->mName;
        }

        UpdateList();

        if ( const auto wanted{ FindPass( mWantedPass ) } ) {
            SelectPass( *wanted );
            mWantedPass.clear();
        }
    }

    auto FrameGraphPanel::TakeSnapshot( const FrameGraph &graph ) -> void {
        // What is selected stays selected, by its name.
        const auto passName{ mPass ? mGraph.mPasses[*mPass].mName : eastl::string{} };
        const auto resourceName{ mResource ? mGraph.mResources[*mResource].mName : eastl::string{} };

        const auto now{ ImGui::GetTime() };
        ankerl::unordered_dense::set<eastl::string> recent{};

        for ( const auto &[name, time]: mLastRuns ) {
            if ( now - time < kRecentTime ) {
                recent.insert( name );
            }
        }

        auto previous{ eastl::exchange( mGraph, graph.MakeSnapshot( recent ) ) };
        auto previousNumbers{ eastl::exchange( mNumbers, eastl::vector<FrameGraphPassNumbers>( mGraph.mPasses.size() ) ) };
        mRevision = graph.GetRevision();
        mSnapshotTime = now;

        // The same passes keep their times, and those that didn't run just now the queue they had.
        for ( usize index{}; index < glm::min( mGraph.mPasses.size(), previous.mPasses.size() ); ++index ) {
            if ( auto &pass{ mGraph.mPasses[index] }; pass.mName == previous.mPasses[index].mName ) {
                mNumbers[index] = previousNumbers[index];
                pass.mQueue = pass.mState == FGPassState::eRan && recent.contains( pass.mName ) && pass.mQueue == rhi::QueueType::eGraphics ? previous.mPasses[index].mQueue : pass.mQueue;
            }
        }

        mIsArranged = false;
        mPass = FindPass( passName );
        mResource.reset();

        for ( u32 index{}; !resourceName.empty() && index < mGraph.mResources.size(); ++index ) {
            const auto &resource{ mGraph.mResources[index] };

            if ( resource.mName == resourceName && ( !mPass || resource.mWriter == *mPass ) ) {
                mResource = index;
            }
        }
    }

    auto FrameGraphPanel::UpdateNumbers( const FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        const auto &profiler{ RenderSystem::Get()->GetContext()->GetGpuProfiler() };
        ankerl::unordered_dense::map<eastl::string_view, f64> times{};

        if ( profiler.GetCaptureCount() > 0 ) {
            for ( const auto &scope: profiler.GetCapture().mScopes ) {
                if ( scope.mView == graph.GetGpuView() && scope.mParent == GpuScope::kNoParent ) {
                    times[scope.mName] += scope.mMilliseconds;
                }
            }
        }

        const auto &statistics{ graph.GetStatisticsManager() };
        mMilliseconds = 0.0;

        for ( usize index{}; index < mGraph.mPasses.size(); ++index ) {
            const auto &name{ mGraph.mPasses[index].mName };
            auto &numbers{ mNumbers[index] };
            const auto time{ times.find( eastl::string_view{ name } ) };
            const f64 milliseconds{ time == times.end() ? 0.0 : time->second };

            if ( time != times.end() ) {
                mLastRuns[name] = ImGui::GetTime();
            }

            numbers.mGpu = numbers.mGpu == 0.0 ? milliseconds : glm::mix( numbers.mGpu, milliseconds, kSmoothing );
            mMilliseconds += numbers.mGpu;

            if ( const auto *node{ statistics.GetNode( name ) } ) {
                numbers.mCpu = node->mLastExecutionTime;
                numbers.mCpuLeast = node->mMinExecutionTime;
                numbers.mCpuMost = node->mMaxExecutionTime;
                numbers.mRunCount = node->mExecutionCount;
                numbers.mCommands = node->mCommands;
            }
        }
    }

    // The passes of all graphs as one list. Each keeps its place while it waits for its next turn.
    auto FrameGraphPanel::UpdateList() -> void {
        MKT_BEGIN_PROFILER();
        const auto &profiler{ RenderSystem::Get()->GetContext()->GetGpuProfiler() };
        const auto now{ ImGui::GetTime() };
        usize place{};

        for ( auto &pass: mList ) {
            pass.mNow = 0.0;
        }

        const auto add{ [&]( const FrameGraph *graph, const eastl::string_view name, const eastl::string_view step, const f64 milliseconds ) {
            const auto isIt{ [&]( const ListedPass &pass ) { return pass.mGraph == graph && pass.mName == name; } };
            auto found{ eastl::find_if( mList.begin() + place, mList.end(), isIt ) };
            found = found == mList.end() ? eastl::find_if( mList.begin(), mList.end(), isIt ) : found;

            if ( found == mList.end() ) {
                found = mList.insert( mList.begin() + place, ListedPass{
                    .mGraph = graph,
                    .mName = eastl::string{ name },
                    .mStep = eastl::string{ step },
                    .mMilliseconds = milliseconds,
                } );
            }

            found->mNow += milliseconds;
            found->mLastRun = now;
            place = static_cast<usize>( found - mList.begin() ) + 1;
        } };

        if ( profiler.GetCaptureCount() > 0 ) {
            for ( const auto &scope: profiler.GetCapture().mScopes ) {
                const auto entry{ eastl::find_if( mEntries.begin(), mEntries.end(), [&]( const Entry &candidate ) { return candidate.mGpuView == scope.mView; } ) };

                if ( scope.mParent == GpuScope::kNoParent && entry != mEntries.end() && !entry->mIsRepeated ) {
                    // Small graphs have no steps: they are one.
                    add( entry->mGraph, scope.mName, scope.mGroup.empty() ? eastl::string_view{ entry->mName } : scope.mGroup, scope.mMilliseconds );
                }
            }
        }
        else {
            // Without times, what is known is the graph that is shown.
            for ( const auto &pass: mGraph.mPasses ) {
                if ( pass.mState == FGPassState::eRan ) {
                    add( mShown, pass.mName, pass.mGroup.empty() ? pass.mName : pass.mGroup, 0.0 );
                }
            }
        }

        eastl::erase_if( mList, [&]( const ListedPass &pass ) { return now - pass.mLastRun > kRecentTime; } );

        for ( auto &pass: mList ) {
            pass.mMilliseconds = pass.mLastRun == now ? glm::mix( pass.mMilliseconds, pass.mNow, kSmoothing ) : pass.mMilliseconds;
        }
    }

    auto FrameGraphPanel::FindPass( const eastl::string_view name ) const -> eastl::optional<u32> {
        const auto found{ eastl::find_if( mGraph.mPasses.begin(), mGraph.mPasses.end(), [&]( const FGSnapshotPass &pass ) { return pass.mName == name; } ) };
        return name.empty() || found == mGraph.mPasses.end() ? eastl::nullopt : eastl::optional{ static_cast<u32>( found - mGraph.mPasses.begin() ) };
    }

    auto FrameGraphPanel::GetStorages() const -> eastl::vector<u32> {
        eastl::vector<u32> storages{};
        ankerl::unordered_dense::set<FGResourceHandle> known{};

        for ( u32 index{}; index < mGraph.mResources.size(); ++index ) {
            const auto &resource{ mGraph.mResources[index] };

            if ( ( resource.mType == FGResourceType::eTexture || resource.mType == FGResourceType::eBuffer ) && known.insert( resource.mHandle ).second ) {
                storages.push_back( index );
            }
        }

        return storages;
    }

    auto FrameGraphPanel::Arrange() -> void {
        if ( mIsArranged ) {
            return;
        }

        mView.mOnlyFor = mShowsOnlySources ? mPass : eastl::nullopt;
        mLayout = LayOutFrameGraph( mGraph, mView );
        mIsArranged = true;
        const auto &moved{ mMovedBoxes[mShownName] };

        for ( auto &box: mLayout.mBoxes ) {
            if ( const auto found{ moved.find( GetBoxKey( box ) ) }; found != moved.end() ) {
                box.mPosition += found->second;
            }
        }
    }

    // Only what the last frame shows, not guesses.
    auto FrameGraphPanel::FindProblems() -> void {
        MKT_BEGIN_PROFILER();

        static constexpr f64 kShortestWait{ 0.05 };        // Milliseconds.
        static constexpr u64 kLeastBytes{ 4 * 1024 * 1024 };
        static constexpr f32 kLongestGap{ 0.4f };          // Of the frame's passes.

        const auto format{ []<typename... Args>( const cstr key, Args &&...arguments ) {
            return string::Format( fmt::runtime( MKT_LOC( key ).c_str() ), eastl::forward<Args>( arguments )... );
        } };
        mProblems.clear();

        // The graphics queue stood still until a pass on the compute queue was done.
        if ( const auto &profiler{ RenderSystem::Get()->GetContext()->GetGpuProfiler() }; profiler.GetCaptureCount() > 0 ) {
            const auto &capture{ profiler.GetCapture() };

            for ( const auto &wait: capture.mWaits ) {
                if ( wait.mFor == GpuScope::kNoParent || wait.mMilliseconds < kShortestWait ) {
                    continue;
                }

                if ( const auto pass{ FindPass( capture.mScopes[wait.mFor].mName ) } ) {
                    mProblems.push_back( {
                        .mKind = FrameGraphProblem::Kind::eWaiting,
                        .mTitle = format( "frame_graph_problem_wait", mGraph.mPasses[*pass].mName ),
                        .mText = MKT_LOC( "frame_graph_problem_wait_text" ),
                        .mGain = string::Format( "{:.2f} ms", wait.mMilliseconds ),
                        .mPass = pass,
                    } );
                }
            }
        }

        for ( u32 index{}; index < mGraph.mPasses.size(); ++index ) {
            const auto &pass{ mGraph.mPasses[index] };
            const auto &commands{ mNumbers[index].mCommands };
            const bool counts{ pass.mType == FGPassType::eGraphics || pass.mType == FGPassType::eCompute };
            const auto work{ commands.mDrawCallCount + commands.mIndirectDrawCallCount + commands.mDispatchCallCount + commands.mRayDispatchCallCount };

            if ( pass.mState == FGPassState::eRan && counts && work == 0 && commands.mBarriers.mCallCount > 0 ) {
                mProblems.push_back( {
                    .mKind = FrameGraphProblem::Kind::eNoWork,
                    .mTitle = format( "frame_graph_problem_no_work", pass.mName ),
                    .mText = MKT_LOC( "frame_graph_problem_no_work_text" ),
                    .mPass = index,
                } );
            }
        }

        // What was in the same storage before a write may still count, so only the last contents can be unread.
        ankerl::unordered_dense::set<FGResourceHandle> isReadNextFrame{};
        ankerl::unordered_dense::map<FGResourceHandle, eastl::vector<u32>> uses{};
        eastl::vector<bool> isContinued( mGraph.mResources.size() );

        for ( const auto &resource: mGraph.mResources ) {
            if ( resource.mWriter == kNone && !resource.mReaders.empty() ) {
                isReadNextFrame.insert( resource.mHandle );
            }

            if ( resource.mPrevious != kNone ) {
                isContinued[resource.mPrevious] = true;
            }

            auto &passes{ uses[resource.mHandle] };

            if ( resource.mWriter != kNone ) {
                passes.push_back( resource.mWriter );
            }

            passes.insert( passes.end(), resource.mReaders.begin(), resource.mReaders.end() );
        }

        for ( u32 index{}; index < mGraph.mResources.size(); ++index ) {
            const auto &resource{ mGraph.mResources[index] };
            const bool isOwn{ resource.mType == FGResourceType::eTexture && !resource.mIsImported && !resource.mIsOutput && resource.mWriter != kNone };

            if ( isOwn && resource.mReaders.empty() && !isContinued[index] && !isReadNextFrame.contains( resource.mHandle ) ) {
                mProblems.push_back( {
                    .mKind = FrameGraphProblem::Kind::eUnread,
                    .mTitle = format( "frame_graph_problem_unread", resource.mName ),
                    .mText = format( "frame_graph_problem_unread_text", mGraph.mPasses[resource.mWriter].mName ),
                    .mGain = FormatMemory( resource.mBytes ),
                    .mPass = resource.mWriter,
                } );
            }
        }

        for ( const auto index: GetStorages() ) {
            const auto &resource{ mGraph.mResources[index] };
            auto &passes{ uses[resource.mHandle] };
            eastl::sort( passes.begin(), passes.end() );

            if ( !resource.mIsTransient || resource.mBytes < kLeastBytes ) {
                continue;
            }

            for ( usize use{ 1 }; use < passes.size(); ++use ) {
                const auto gap{ passes[use] - passes[use - 1] };

                if ( static_cast<f32>( gap ) > kLongestGap * static_cast<f32>( mGraph.mPasses.size() ) ) {
                    mProblems.push_back( {
                        .mKind = FrameGraphProblem::Kind::eMemory,
                        .mTitle = format( "frame_graph_problem_memory", resource.mName ),
                        .mText = format( "frame_graph_problem_memory_text", mGraph.mPasses[passes[use - 1]].mName, mGraph.mPasses[passes[use]].mName, gap ),
                        .mGain = FormatMemory( resource.mBytes ),
                        .mPass = passes[use],
                    } );
                    break;
                }
            }
        }

        const auto unused{ eastl::count_if( mGraph.mPasses.begin(), mGraph.mPasses.end(), []( const FGSnapshotPass &pass ) { return pass.mState == FGPassState::eUnused; } ) };

        if ( unused > 0 ) {
            mProblems.push_back( {
                .mKind = FrameGraphProblem::Kind::eLeftOut,
                .mTitle = format( "frame_graph_problem_left_out", unused ),
                .mText = MKT_LOC( "frame_graph_problem_left_out_text" ),
            } );
        }
    }

    // =================================================
    // The window

    auto FrameGraphPanel::OnRender( f32 ) -> void {
        MKT_BEGIN_PROFILER();

        // A page is finished even if nobody looks any more.
        const bool isSaving{ mSaver.Update() };

        if ( !mPanelIsVisible ) {
            mPictures.reset();
            return;
        }

        ImGui::SetNextWindowSize( { 1400.0f, 800.0f }, ImGuiCond_FirstUseEver );

        // The strips reach the window's edges, and each part has its own padding.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) };
        ImGui::PopStyleVar();

        if ( isOpen ) {
            mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows );
            mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_RootAndChildWindows );
            Update();

            if ( !mPictures ) {
                mPictures = eastl::make_unique<FrameGraphPictures>();
            }

            if ( !isSaving ) {
                mPictures->Begin( mShown, mIsHeld );
            }

            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2{ kLine, kLine } );
            DrawTopStrip();
            DrawSidebar();
            ImGui::SameLine();

            const auto fontSize{ ImGui::GetFontSize() };
            const bool hasDetails{ mTab != Tab::eProblems && ( mPass || mResource || !mSelectedGroup.empty() ) };

            // Kept while the window is too small for it.
            const auto most{ glm::max( ImGui::GetContentRegionAvail().x / fontSize - kLeastContentWidth, kLeastDetailsWidth ) };
            const auto detailsWidth{ glm::min( mDetailsWidth, most ) * fontSize };
            const auto width{ ImGui::GetContentRegionAvail().x - ( hasDetails ? detailsWidth + kSplitterWidth : 0.0f ) };

            if ( ImGui::BeginChild( "Content", { glm::max( width, fontSize ), 0.0f }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
                if ( mEntries.empty() ) {
                    ImGui::TextDisabled( "%s", MKT_LOC( "frame_graph_none" ).c_str() );
                }
                else if ( mTab == Tab::eGraph ) {
                    DrawGraph();
                }
                else if ( mTab == Tab::eMemory ) {
                    DrawMemory();
                }
                else {
                    DrawProblems();
                }
            }

            ImGui::EndChild();

            if ( hasDetails ) {
                ImGui::SameLine( 0.0f, 0.0f );
                DrawSplitter();

                if ( ImGui::IsItemActive() ) {
                    mDetailsWidth = glm::clamp( ( detailsWidth - ImGui::GetIO().MouseDelta.x ) / fontSize, kLeastDetailsWidth, most );
                }

                ImGui::SameLine( 0.0f, 0.0f );
                DrawSelection();
            }

            ImGui::PopStyleVar();
        }

        ImGui::End();
    }

    auto FrameGraphPanel::DrawTopStrip() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto padding{ fontSize * kStripPadding };
        const auto &style{ ImGui::GetStyle() };
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() );

        if ( imgui::widget::BeginStrip( "Top", {}, { padding, padding }, ImGuiChildFlags_AutoResizeY ) ) {
            const eastl::array tabs{
                imgui::widget::Segment{ .mName = MKT_LOC( "frame_graph_tab_graph" ).c_str() },
                imgui::widget::Segment{ .mName = MKT_LOC( "frame_graph_tab_memory" ).c_str() },
                imgui::widget::Segment{ .mName = MKT_LOC( "frame_graph_tab_problems" ).c_str() },
            };
            auto tab{ static_cast<usize>( mTab ) };

            if ( imgui::widget::SegmentedControl( "Tabs", tabs, tab ) ) {
                mTab = static_cast<Tab>( tab );
            }

            const auto &hold{ MKT_LOC( mIsHeld ? "frame_graph_go_on" : "frame_graph_hold" ) };
            const auto &save{ MKT_LOC( "frame_graph_save" ) };
            const auto getWidth{ [&]( const eastl::string &name ) { return ImGui::CalcTextSize( name.c_str() ).x + style.FramePadding.x * 2.0f; } };
            const auto gap{ fontSize * 0.5f };
            const auto rightWidth{ getWidth( hold ) + getWidth( save ) + gap };
            const auto end{ ImGui::GetWindowWidth() - padding };

            ImGui::SameLine( 0.0f, fontSize );
            ImGui::AlignTextToFramePadding();
            const auto ran{ eastl::count_if( mGraph.mPasses.begin(), mGraph.mPasses.end(), []( const FGSnapshotPass &pass ) { return pass.mState == FGPassState::eRan; } ) };
            const auto summary{ string::Format( fmt::runtime( MKT_LOC( "frame_graph_summary" ).c_str() ), ran, mGraph.mPasses.size() ) };

            if ( ImGui::GetCursorPosX() + ImGui::CalcTextSize( summary.c_str() ).x < end - rightWidth ) {
                ImGui::TextDisabled( "%s", summary.c_str() );
            }

            ImGui::SameLine( glm::max( end - rightWidth, ImGui::GetCursorPosX() ) );

            if ( ImGui::Button( hold.c_str() ) ) {
                mIsHeld = !mIsHeld;
            }

            imgui::widget::TooltipText( MKT_LOC( "frame_graph_hold_help" ) );
            ImGui::SameLine( 0.0f, gap );

            ImGui::BeginDisabled( mSaver.IsBusy() || mEntries.empty() );

            if ( ImGui::Button( save.c_str() ) ) {
                ImGui::OpenPopup( "Save" );
            }

            ImGui::EndDisabled();
            ImGui::SetNextWindowPos( { ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y + style.ItemInnerSpacing.y }, ImGuiCond_Always, { 1.0f, 0.0f } );
            DrawSaveMenu();
        }

        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    auto FrameGraphPanel::DrawSidebar() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto padding{ fontSize * kStripPadding };

        if ( imgui::widget::BeginStrip( "Sidebar", { fontSize * kSidebarWidth, 0.0f }, { padding, padding } ) ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ fontSize * 0.5f, fontSize * 0.35f } };
            imgui::widget::SearchFilter( "##Search", mSearch, MKT_LOC( "frame_graph_search" ) );

            const bool hasOptions{ mTab == Tab::eGraph };
            const auto height{ ImGui::GetContentRegionAvail().y - ( hasOptions ? mOptionsHeight : 0.0f ) };

            if ( ImGui::BeginChild( "Passes", { 0.0f, glm::max( height, fontSize * kLeastListHeight ) } ) ) {
                if ( mSearch.IsActive() ) {
                    DrawFoundPasses();
                }
                else {
                    DrawPassList();
                }
            }

            ImGui::EndChild();

            // As high as they were in the last frame.
            if ( hasOptions ) {
                const auto start{ ImGui::GetCursorPosY() };
                DrawOptions();
                mOptionsHeight = ImGui::GetCursorPosY() - start + ImGui::GetStyle().ItemSpacing.y;
            }
        }

        ImGui::EndChild();
    }

    auto FrameGraphPanel::DrawListRow( const eastl::string_view name, const eastl::string_view detail, const bool isSelected ) const -> bool {
        const auto position{ ImGui::GetCursorScreenPos() };
        const auto end{ position.x + ImGui::GetContentRegionAvail().x };
        const bool isClicked{ ImGui::Selectable( "##Row", isSelected ) };
        const auto bottom{ position.y + ImGui::GetTextLineHeight() };
        const auto gap{ ImGui::GetFontSize() * 0.3f };
        const auto detailStart{ end - gap - ImGui::CalcTextSize( detail.begin(), detail.end() ).x };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddText( { detailStart, position.y }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), detail.begin(), detail.end() );
        ImGui::RenderTextEllipsis( draw, { position.x + gap, position.y }, { detailStart - gap, bottom }, detailStart - gap, name.begin(), name.end(), nullptr );
        return isClicked;
    }

    // One line for each step of the frame, which opens to show its passes.
    auto FrameGraphPanel::DrawPassList() -> void {
        struct Step {
            const ListedPass *mFirst{};
            eastl::vector<const ListedPass *> mPasses{};
            f64 mMilliseconds{};
        };

        eastl::vector<Step> steps{};

        for ( const auto &pass: mList ) {
            auto step{ eastl::find_if( steps.begin(), steps.end(), [&]( const Step &other ) { return other.mFirst->mGraph == pass.mGraph && other.mFirst->mStep == pass.mStep; } ) };

            if ( step == steps.end() ) {
                step = steps.insert( steps.end(), Step{ .mFirst = MKT_ADDRESSOF( pass ) } );
            }

            step->mPasses.push_back( MKT_ADDRESSOF( pass ) );
            step->mMilliseconds += pass.mMilliseconds;
        }

        static constexpr f32 kArrowScale{ 0.7f };
        const auto arrowWidth{ ImGui::GetFontSize() };
        const auto selected{ mPass ? mGraph.mPasses[*mPass].mName : eastl::string{} };
        const auto isSelected{ [&]( const ListedPass *pass ) { return pass->mGraph == mShown && pass->mName == selected; } };
        const auto formatTime{ []( const f64 milliseconds ) { return string::Format( "{:.2f} ms", milliseconds ); } };
        const ListedPass *clicked{};
        const Step *clickedStep{};
        int id{};

        // Where something else was clicked, the list follows.
        const auto follow{ [&]( const bool isIt ) {
            if ( isIt && mListedPass != selected && !ImGui::IsItemVisible() ) {
                ImGui::SetScrollHereY();
            }
        } };

        for ( const auto &step: steps ) {
            const auto &name{ step.mFirst->mStep };
            const bool hasMany{ step.mPasses.size() > 1 };
            const bool isOpen{ hasMany && mOpenSteps.contains( name ) };
            const bool hasSelection{ eastl::any_of( step.mPasses.begin(), step.mPasses.end(), isSelected ) };
            const bool isPicked{ step.mFirst->mGraph == mShown && !mSelectedGroup.empty() && mSelectedGroup == name };
            ImGui::PushID( id++ );

            if ( hasMany ) {
                auto start{ ImGui::GetCursorScreenPos() };

                if ( ImGui::InvisibleButton( "Open", { arrowWidth, ImGui::GetTextLineHeight() } ) && mOpenSteps.erase( name ) == 0 ) {
                    mOpenSteps.insert( name );
                }

                const auto color{ ImGui::GetColorU32( ImGui::IsItemHovered() ? ImGuiCol_Text : ImGuiCol_TextDisabled ) };
                start.y += ImGui::GetFontSize() * ( 1.0f - kArrowScale ) * 0.5f;
                ImGui::RenderArrow( ImGui::GetWindowDrawList(), start, color, isOpen ? ImGuiDir_Down : ImGuiDir_Right, kArrowScale );
            }
            else {
                ImGui::Dummy( { arrowWidth, ImGui::GetTextLineHeight() } );
            }

            ImGui::SameLine( 0.0f, 0.0f );
            clickedStep = DrawListRow( name, formatTime( step.mMilliseconds ), isPicked || ( hasSelection && !isOpen ) ) ? MKT_ADDRESSOF( step ) : clickedStep;
            follow( hasSelection && !isOpen );

            for ( usize index{}; isOpen && index < step.mPasses.size(); ++index ) {
                const auto *pass{ step.mPasses[index] };
                ImGui::PushID( static_cast<int>( index ) );
                ImGui::Dummy( { arrowWidth * 2.0f, ImGui::GetTextLineHeight() } );
                ImGui::SameLine( 0.0f, 0.0f );
                clicked = DrawListRow( pass->mName, formatTime( pass->mMilliseconds ), isSelected( pass ) ) ? pass : clicked;
                follow( isSelected( pass ) );
                ImGui::PopID();
            }

            ImGui::PopID();
        }

        mListedPass = selected;

        if ( clickedStep ) {
            const auto index{ clickedStep->mFirst->mGraph == mShown ? FindPass( clickedStep->mFirst->mName ) : eastl::nullopt };

            if ( index && clickedStep->mPasses.size() > 1 && mGraph.mPasses[*index].mGroup == clickedStep->mFirst->mStep ) {
                SelectGroup( clickedStep->mFirst->mStep );
                mLookAt = index;
            }
            else {
                clicked = clickedStep->mFirst;
            }
        }

        if ( clicked ) {
            SelectPass( *clicked );
        }
    }

    // What is searched for: passes of any graph, those of this one that didn't run, and images.
    auto FrameGraphPanel::DrawFoundPasses() -> void {
        const auto selected{ mPass ? mGraph.mPasses[*mPass].mName : eastl::string{} };
        const ListedPass *clicked{};
        int id{};
        bool isEmpty{ true };

        const auto drawFound{ [&]( const eastl::string &name, const eastl::string_view detail, const bool isSelected ) {
            ImGui::PushID( id++ );
            const bool isFound{ mSearch.PassFilter( name.c_str() ) };
            const bool isClicked{ isFound && DrawListRow( name, detail, isSelected ) };
            isEmpty = isEmpty && !isFound;
            ImGui::PopID();
            return isClicked;
        } };

        for ( const auto &pass: mList ) {
            if ( drawFound( pass.mName, string::Format( "{:.2f} ms", pass.mMilliseconds ), pass.mGraph == mShown && pass.mName == selected ) ) {
                clicked = MKT_ADDRESSOF( pass );
            }
        }

        for ( u32 index{}; index < mGraph.mPasses.size(); ++index ) {
            const auto &pass{ mGraph.mPasses[index] };

            if ( pass.mState != FGPassState::eRan && drawFound( pass.mName, MKT_LOC( "frame_graph_idle" ), pass.mName == selected ) ) {
                SelectPass( index );
            }
        }

        // Every write of an image has its own entry; its first one is enough here.
        for ( const auto index: GetStorages() ) {
            const auto &resource{ mGraph.mResources[index] };
            const auto &kind{ MKT_LOC( resource.mType == FGResourceType::eTexture ? "frame_graph_image" : "frame_graph_buffer" ) };

            if ( drawFound( resource.mName, kind, mResource == index ) ) {
                SelectResource( index );
            }
        }

        if ( isEmpty ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "renderer_search_nothing" ).c_str() );
        }

        if ( clicked ) {
            SelectPass( *clicked );
        }
    }

    auto FrameGraphPanel::DrawOptions() -> void {
        const auto option{ [this]( const cstr key, bool &value ) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( key ).c_str() );
            ImGui::SameLine( ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - imgui::widget::GetToggleSwitchWidth() );
            ImGui::PushID( key );

            if ( imgui::widget::ToggleSwitch( "##Value", value ) ) {
                mIsArranged = false;
            }

            ImGui::PopID();
        } };

        ImGui::Spacing();
        imgui::widget::StrongText( MKT_LOC( "frame_graph_show" ).c_str() );
        option( "frame_graph_show_pictures", mView.mShowsPictures );
        option( "frame_graph_show_sources", mShowsOnlySources );
        option( "frame_graph_show_buffers", mView.mShowsBuffers );
        option( "frame_graph_show_skipped", mView.mShowsSkipped );

        // Every group open is all passes, one by one.
        bool isAllOpen{ eastl::all_of( mGraph.mPasses.begin(), mGraph.mPasses.end(), [this]( const FGSnapshotPass &pass ) {
            return pass.mGroup.empty() || mView.mOpenGroups.contains( pass.mGroup );
        } ) };
        const bool wasAllOpen{ isAllOpen };
        option( "frame_graph_show_all_passes", isAllOpen );

        if ( isAllOpen != wasAllOpen ) {
            mView.mOpenGroups.clear();

            for ( const auto &pass: mGraph.mPasses ) {
                if ( isAllOpen && !pass.mGroup.empty() ) {
                    mView.mOpenGroups.insert( pass.mGroup );
                }
            }
        }

        ImGui::Spacing();
        imgui::widget::StrongText( MKT_LOC( "frame_graph_color_by" ).c_str() );
        const eastl::array choices{
            imgui::widget::Segment{ .mName = MKT_LOC( "frame_graph_kind" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "frame_graph_time" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "frame_graph_queue" ).c_str() },
        };
        auto choice{ static_cast<usize>( mColorBy ) };

        if ( imgui::widget::SegmentedControl( "ColorBy", choices, choice ) ) {
            mColorBy = static_cast<ColorBy>( choice );
        }

        DrawLegend();
    }

    auto FrameGraphPanel::DrawLegend() const -> void {
        const auto entry{ []( const cstr key, const float3 &color ) {
            const auto fontSize{ ImGui::GetFontSize() };
            const auto start{ ImGui::GetCursorScreenPos() };
            const auto middle{ start.y + ImGui::GetTextLineHeight() * 0.5f };
            const auto half{ fontSize * 0.3f };
            ImGui::GetWindowDrawList()->AddRectFilled( { start.x, middle - half }, { start.x + half * 2.0f, middle + half }, ImGui::GetColorU32( ImVec4{ color.r, color.g, color.b, 1.0f } ), 2.0f );
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + fontSize );
            ImGui::TextDisabled( "%s", MKT_LOC( key ).c_str() );
        } };

        if ( mColorBy == ColorBy::eKind ) {
            entry( "frame_graph_kind_draws", part_color::kBlue );
            entry( "frame_graph_kind_compute", part_color::kViolet );
            entry( "frame_graph_kind_rays", part_color::kOrange );
            entry( "frame_graph_kind_others", kQuietKind );
        }
        else if ( mColorBy == ColorBy::eQueue ) {
            entry( "frame_graph_queue_graphics", part_color::kBlue );
            entry( "frame_graph_queue_compute", part_color::kViolet );
        }
        else {
            entry( "frame_graph_time_most", part_color::kOrange );
            entry( "frame_graph_time_least", kQuietKind * 0.7f );
        }
    }

    auto FrameGraphPanel::DrawSaveMenu() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ fontSize * 0.5f, fontSize * 0.5f } };

        if ( !ImGui::BeginPopup( "Save" ) ) {
            return;
        }

        const auto item{ [this]( const cstr nameKey, const cstr helpKey, const FileFormat format ) {
            if ( imgui::widget::MenuItem( MKT_LOC( nameKey ).c_str() ) ) {
                Save( format );
            }

            imgui::widget::TooltipText( MKT_LOC( helpKey ) );
        } };
        item( "frame_graph_page_file", "frame_graph_page_file_help", FileFormat::ePage );
        item( "frame_graph_json_file", "frame_graph_json_file_help", FileFormat::eJson );
        item( "frame_graph_dot_file", "frame_graph_dot_file_help", FileFormat::eDot );
        ImGui::EndPopup();
    }

    auto FrameGraphPanel::MakeReport() -> FrameGraphReport {
        FindProblems();
        auto &system{ RenderSystem::Get() };
        const auto *device{ system->GetGpuDevice() };
        return FrameGraphReport{
            .mView = mShownName,
            .mScene = mState && mState->mActiveScene ? eastl::string{ mState->mActiveScene->GetName() } : eastl::string{},
            .mDevice = eastl::string{ device->GetDeviceName() },
            .mGraphicsApi = rhi::GetGraphicsApiName( system->GetActiveGraphicsApi() ),
            .mDriver = eastl::string{ device->GetDriverVersion() },
            .mMilliseconds = mMilliseconds,
            .mGraph = mGraph,
            .mNumbers = mNumbers,
            .mProblems = mProblems,
        };
    }

    auto FrameGraphPanel::Save( const FileFormat format ) -> void {
        static constexpr eastl::array kNames{ "FrameGraph.html", "FrameGraph.json", "FrameGraph.dot" };
        static constexpr eastl::array kTypes{ "html", "json", "dot" };
        static constexpr eastl::array kTypeNames{ "frame_graph_page_file", "frame_graph_json_file", "frame_graph_dot_file" };
        static constexpr int kIndent{ 2 };

        const auto place{ static_cast<usize>( format ) };
        const auto path{ filesystem::SaveFileDialog( kNames[place], { { MKT_LOC( kTypeNames[place] ).c_str(), kTypes[place] } } ) };

        if ( path.IsEmpty() ) {
            return;
        }

        if ( format == FileFormat::ePage ) {
            mSaver.Start( MakeReport(), mShown, path );
            return;
        }

        const auto json{ format == FileFormat::eJson ? DescribeFrameGraph( MakeReport() ).dump( kIndent ) : std::string{} };
        const auto text{ format == FileFormat::eDot ? ToDot( mGraph ) : eastl::string{ json.data(), json.size() } };

        if ( !filesystem::ReplaceFileContents( path, text.data(), text.size() ) ) {
            MKT_CORE_LOGGER_ERROR( "{} could not be written", path.GetC_Str() );
        }
    }

    // =================================================
    // The selection

    auto FrameGraphPanel::SelectPass( const u32 index ) -> void {
        mPass = index;
        mResource.reset();
        mSelectedGroup.clear();
        mLookAt = index;
        mIsArranged = mIsArranged && !mShowsOnlySources;

        // A pass that doesn't show would be selected without a trace.
        const auto &pass{ mGraph.mPasses[index] };

        if ( pass.mState != FGPassState::eRan && !mView.mShowsSkipped ) {
            mView.mShowsSkipped = true;
            mIsArranged = false;
        }
    }

    // One of another graph brings that one with it.
    auto FrameGraphPanel::SelectPass( const ListedPass &pass ) -> void {
        if ( const auto index{ pass.mGraph == mShown ? FindPass( pass.mName ) : eastl::nullopt } ) {
            SelectPass( *index );
            return;
        }

        mWantedPass = pass.mName;
        mFits |= mShown != pass.mGraph;
        mShown = pass.mGraph;
        mShownName.clear();
        mRevision = ~u64{};
        mSnapshotTime = 0.0;
        mLastRuns.clear();
        mShowsAll = false;
        mIsHeld = false;
    }

    auto FrameGraphPanel::SelectGroup( const eastl::string_view name ) -> void {
        mSelectedGroup = name;
        mPass.reset();
        mResource.reset();
        mIsArranged = mIsArranged && !mShowsOnlySources;
    }

    auto FrameGraphPanel::ToggleGroup( const eastl::string &name ) -> void {
        if ( mView.mOpenGroups.erase( name ) == 0 ) {
            mView.mOpenGroups.insert( name );
        }

        mIsArranged = false;
    }

    auto FrameGraphPanel::IsSelected( const FrameGraphBox &box ) const -> bool {
        const auto &group{ mGraph.mPasses[box.mPasses.front()].mGroup };
        return ( mPass && eastl::find( box.mPasses.begin(), box.mPasses.end(), *mPass ) != box.mPasses.end() ) || ( !mSelectedGroup.empty() && group == mSelectedGroup );
    }

    auto FrameGraphPanel::SelectResource( const u32 index ) -> void {
        const auto &resource{ mGraph.mResources[index] };

        if ( const auto pass{ resource.mWriter != kNone ? resource.mWriter : resource.mReaders.empty() ? kNone : resource.mReaders.front() }; pass != kNone ) {
            SelectPass( pass );
        }

        mResource = index;
    }

    // The line beside the selection, by which it gets wider or narrower.
    auto FrameGraphPanel::DrawSplitter() -> void {
        ImGui::InvisibleButton( "Splitter", { kSplitterWidth, glm::max( ImGui::GetContentRegionAvail().y, 1.0f ) } );

        if ( ImGui::IsItemHovered() || ImGui::IsItemActive() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeEW );
            ImGui::GetWindowDrawList()->AddRectFilled( ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32( ImGuiCol_SeparatorHovered ) );
        }
    }

    auto FrameGraphPanel::DrawSelection() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const ImVec2 padding{ fontSize * 0.9f, fontSize * 0.9f };

        if ( imgui::widget::BeginStrip( "Details", {}, padding ) ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ fontSize * 0.4f, fontSize * 0.4f } };

            if ( mResource ) {
                DrawResourceDetails( *mResource );
            }
            else if ( mPass ) {
                DrawPassDetails( *mPass );
            }
            else {
                DrawGroupDetails();
            }
        }

        ImGui::EndChild();
    }

    static auto BeginValues() -> bool {
        if ( !ImGui::BeginTable( "Values", 2, ImGuiTableFlags_SizingStretchProp ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "Name", ImGuiTableColumnFlags_WidthStretch, 0.4f );
        ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, 0.6f );
        return true;
    }

    static auto DrawValue( const cstr nameKey, const eastl::string &value ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled( "%s", MKT_LOC( nameKey ).c_str() );
        ImGui::TableNextColumn();
        ImGui::TextWrapped( "%s", value.c_str() );
    }

    auto FrameGraphPanel::DrawPassDetails( const u32 index ) -> void {
        static constexpr eastl::array kKinds{ "frame_graph_kind_draws", "frame_graph_kind_compute", "frame_graph_kind_rays", "frame_graph_kind_copies",
            "frame_graph_kind_decode", "frame_graph_kind_encode", "frame_graph_kind_generic" };
        static constexpr eastl::array kStates{ "frame_graph_state_ran", "frame_graph_state_idle", "frame_graph_state_unused", "frame_graph_state_disabled" };
        static constexpr eastl::array kPolicies{ "frame_graph_runs_frame", "frame_graph_runs_wake", "frame_graph_runs_once" };
        static constexpr f64 kNanoseconds{ 1'000'000.0 }; // in a millisecond

        const auto &pass{ mGraph.mPasses[index] };
        const auto &numbers{ mNumbers[index] };
        const auto format{ []<typename... Args>( const cstr key, Args &&...arguments ) {
            return string::Format( fmt::runtime( MKT_LOC( key ).c_str() ), eastl::forward<Args>( arguments )... );
        } };

        imgui::widget::StrongText( pass.mName.c_str() );
        const auto &queue{ MKT_LOC( pass.mQueue == rhi::QueueType::eCompute ? "frame_graph_queue_compute" : "frame_graph_queue_graphics" ) };
        ImGui::TextDisabled( "%s", format( "frame_graph_place", MKT_LOC( kKinds[static_cast<usize>( pass.mType )] ), queue, index + 1, mGraph.mPasses.size() ).c_str() );
        ImGui::Spacing();

        if ( const auto image{ eastl::find_if( pass.mWrites.begin(), pass.mWrites.end(), [this]( const u32 write ) { return mGraph.mResources[write].mType == FGResourceType::eTexture; } ) };
            image != pass.mWrites.end() ) {
            DrawLargePicture( *image );
        }

        if ( BeginValues() ) {
            const auto share{ mMilliseconds > 0.0 ? numbers.mGpu / mMilliseconds * 100.0 : 0.0 };
            DrawValue( "frame_graph_gpu", format( "frame_graph_gpu_value", numbers.mGpu, share ) );

            if ( const auto pixels{ static_cast<f64>( pass.mOutputSize.x ) * pass.mOutputSize.y }; pixels > 0.0 && numbers.mGpu > 0.0 ) {
                DrawValue( "frame_graph_per_pixel", string::Format( "{:.2f} ns", numbers.mGpu * kNanoseconds / pixels ) );
            }

            DrawValue( "frame_graph_cpu", format( "frame_graph_cpu_value", numbers.mCpu, numbers.mCpuLeast, numbers.mCpuMost ) );
            const auto &commands{ numbers.mCommands };
            const auto count{ [&]( const cstr key, const u64 value ) {
                if ( value > 0 ) {
                    DrawValue( key, string::Format( "{}", value ) );
                }
            } };
            count( "frame_graph_draws", commands.mDrawCallCount + commands.mIndirectDrawCallCount );
            count( "frame_graph_dispatches", commands.mDispatchCallCount );
            count( "frame_graph_ray_dispatches", commands.mRayDispatchCallCount );
            DrawValue( "frame_graph_barriers", format( "frame_graph_barriers_value", commands.mBarriers.mImageCount + commands.mBarriers.mBufferCount + commands.mBarriers.mMemoryCount, commands.mBarriers.mCallCount ) );

            DrawValue( "frame_graph_runs", format( "frame_graph_runs_value", MKT_LOC( kPolicies[static_cast<usize>( pass.mPolicy )] ), numbers.mRunCount ) );

            if ( !pass.mGroup.empty() ) {
                DrawValue( "frame_graph_group", pass.mGroup );
            }

            ImGui::EndTable();
        }

        DrawResourceButtons( "frame_graph_reads", pass.mReads, pass.mReadStages );
        DrawResourceButtons( "frame_graph_writes", pass.mWrites, pass.mWriteStages );
        ImGui::Spacing();
        ImGui::TextWrapped( "%s", MKT_LOC( kStates[static_cast<usize>( pass.mState )] ).c_str() );
        ImGui::Spacing();

        if ( pass.mFile && *pass.mFile ) {
            const filesystem::Path file{ pass.mFile };

            if ( ImGui::Button( MKT_LOC( "frame_graph_open_source" ).c_str() ) && !filesystem::OpenInTextEditor( file, mState->mExternalEditor ) ) {
                MKT_CORE_LOGGER_ERROR( "{} could not be opened", pass.mFile );
            }

            imgui::widget::TooltipText( pass.mFile );
            ImGui::SameLine();
            ImGui::TextDisabled( "%s:%u", eastl::string{ file.GetFilename() }.c_str(), pass.mLine );
            DrawSource( pass );
        }
    }

    // To look at only. It fills the room that is left.
    auto FrameGraphPanel::DrawSource( const FGSnapshotPass &pass ) -> void {
        if ( mSourceFile != pass.mFile ) {
            const filesystem::Path path{ pass.mFile };
            const auto file{ path.Exists() ? filesystem::FileService::Get()->ReadFile( path ) : filesystem::FileHandle{} };
            mSourceFile = pass.mFile;
            mSourceLine = 0;
            mHasSource = !file.IsEmpty();
            mSource.SetText( mHasSource ? file->GetContentsString() : eastl::string{} );
        }

        if ( !mHasSource ) {
            return;
        }

        if ( mSourceLine != pass.mLine ) {
            mSourceLine = pass.mLine;
            const auto line{ static_cast<i32>( pass.mLine ) - 1 };
            mSource.ClearMarkers();
            mSource.AddMarker( line, imgui::GetColor( imgui::ThemeColor::eAccent ), {} );
            mSource.ShowLine( line );
        }

        const auto room{ ImGui::GetContentRegionAvail() };
        mSource.Draw( "##Source", { room.x, glm::max( room.y, ImGui::GetFontSize() * kLeastSourceHeight ) } );
    }

    auto FrameGraphPanel::DrawGroupDetails() -> void {
        const auto name{ mSelectedGroup };
        eastl::vector<u32> passes{};
        f64 milliseconds{};

        for ( u32 index{}; index < mGraph.mPasses.size(); ++index ) {
            if ( mGraph.mPasses[index].mGroup == name && ( mView.mShowsSkipped || mGraph.mPasses[index].mState == FGPassState::eRan ) ) {
                passes.push_back( index );
                milliseconds += mNumbers[index].mGpu;
            }
        }

        imgui::widget::StrongText( name.c_str() );
        ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "frame_graph_passes" ).c_str() ), passes.size() ).c_str() );
        ImGui::Spacing();

        if ( BeginValues() ) {
            const auto share{ mMilliseconds > 0.0 ? milliseconds / mMilliseconds * 100.0 : 0.0 };
            DrawValue( "frame_graph_gpu", string::Format( fmt::runtime( MKT_LOC( "frame_graph_gpu_value" ).c_str() ), milliseconds, share ) );
            ImGui::EndTable();
        }

        if ( ImGui::Button( MKT_LOC( mView.mOpenGroups.contains( name ) ? "frame_graph_close_group" : "frame_graph_open_group" ).c_str() ) ) {
            ToggleGroup( name );
        }

        DrawPassButtons( "frame_graph_group_passes", passes );
    }

    auto FrameGraphPanel::DrawResourceDetails( const u32 index ) -> void {
        const auto &resource{ mGraph.mResources[index] };
        const bool isTexture{ resource.mType == FGResourceType::eTexture };
        const auto format{ []<typename... Args>( const cstr key, Args &&...arguments ) {
            return string::Format( fmt::runtime( MKT_LOC( key ).c_str() ), eastl::forward<Args>( arguments )... );
        } };

        imgui::widget::StrongText( resource.mName.c_str() );
        ImGui::TextDisabled( "%s", MKT_LOC( isTexture ? "frame_graph_image" : "frame_graph_buffer" ).c_str() );
        ImGui::Spacing();

        if ( isTexture ) {
            DrawLargePicture( index );
        }

        if ( BeginValues() ) {
            if ( isTexture ) {
                DrawValue( "frame_graph_size", resource.mSize.z > 1 ? string::Format( "{} x {} x {}", resource.mSize.x, resource.mSize.y, resource.mSize.z )
                                                                   : string::Format( "{} x {}", resource.mSize.x, resource.mSize.y ) );
                DrawValue( "frame_graph_format", rhi::GetFormatInfo( resource.mFormat ).mName );

                if ( resource.mMipCount > 1 ) {
                    DrawValue( "frame_graph_mips", string::Format( "{}", resource.mMipCount ) );
                }
            }

            DrawValue( "frame_graph_memory", FormatMemory( resource.mBytes ) );
            DrawValue( "frame_graph_lives", resource.mIsTransient ? format( "frame_graph_lives_value", resource.mFirstPass + 1, glm::min<usize>( resource.mLastPass + 1, mGraph.mPasses.size() ) )
                                                                  : MKT_LOC( resource.mIsImported ? "frame_graph_lives_outside" : "frame_graph_lives_always" ) );
            ImGui::EndTable();
        }

        if ( resource.mWriter != kNone ) {
            DrawPassButtons( "frame_graph_written_by", { &resource.mWriter, 1 } );
        }

        DrawPassButtons( "frame_graph_used_by", resource.mReaders );

        // Every write of the same image, to follow it through the frame.
        eastl::vector<u32> writers{};

        for ( const auto &other: mGraph.mResources ) {
            if ( other.mHandle == resource.mHandle && other.mWriter != kNone && other.mWriter != resource.mWriter ) {
                writers.push_back( other.mWriter );
            }
        }

        DrawPassButtons( "frame_graph_also_written_by", writers );
    }

    /** A value under the mouse, with the channels that the format has. */
    MKT_NODISCARD static auto FormatValue( const float4 &value, const rhi::FormatInfo &format ) -> eastl::string {
        const eastl::array channels{ format.mHasRed || format.mHasDepth, format.mHasGreen, format.mHasBlue, format.mHasAlpha };
        const auto bits{ eastl::bit_cast<uint4>( value ) };
        eastl::string text{};

        for ( i32 channel{}; channel < 4; ++channel ) {
            if ( !channels[static_cast<usize>( channel )] ) {
                continue;
            }

            text += text.empty() ? "" : "   ";

            if ( format.mKind != rhi::FormatKind::Integer ) {
                text += string::Format( "{:.4g}", value[channel] );
            }
            else if ( format.mIsSigned ) {
                text += string::Format( "{}", static_cast<i32>( bits[channel] ) );
            }
            else {
                text += string::Format( "{}", bits[channel] );
            }
        }

        return text;
    }

    auto FrameGraphPanel::DrawLargePicture( const u32 index ) -> void {
        static constexpr f32 kHighest{ 24.0f };// In font sizes.
        const auto &resource{ mGraph.mResources[index] };

        // Only what a pass wrote in this frame can be looked at.
        if ( resource.mWriter == kNone || !mPictures ) {
            return;
        }

        const auto picture{ mPictures->GetLarge( mGraph.mPasses[resource.mWriter].mName, resource, mPictureOptions ) };
        const auto fontSize{ ImGui::GetFontSize() };
        const auto room{ ImGui::GetContentRegionAvail().x };
        const auto aspect{ picture ? picture->mAspect : static_cast<f32>( resource.mSize.x ) / static_cast<f32>( glm::max( resource.mSize.y, 1u ) ) };
        const auto width{ glm::min( room, fontSize * kHighest * aspect ) };
        const ImVec2 size{ width, width / aspect };
        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( room - width ) * 0.5f );
        ImGui::InvisibleButton( "Picture", { glm::max( size.x, 1.0f ), glm::max( size.y, 1.0f ) } );
        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_FrameBg ) );

        if ( picture ) {
            const auto start{ picture->mStart };
            const auto end{ picture->mEnd };
            draw->AddImage( imgui::ImGuiService::Get()->GetTextureID( picture->mImage ), minimum, maximum, { start.x, start.y }, { end.x, end.y } );
        }

        const auto &format{ rhi::GetFormatInfo( resource.mFormat ) };
        const auto &findings{ mPictures->GetFindings() };

        if ( picture && ImGui::IsItemHovered() ) {
            const auto &mouse{ ImGui::GetIO().MousePos };
            mPictureOptions.mPoint = glm::clamp( float2{ mouse.x - minimum.x, mouse.y - minimum.y } / float2{ size.x, size.y }, 0.0f, 1.0f );
            const auto x{ static_cast<u32>( mPictureOptions.mPoint.x * static_cast<f32>( resource.mSize.x ) ) };
            const auto y{ static_cast<u32>( mPictureOptions.mPoint.y * static_cast<f32>( resource.mSize.y ) ) };
            ImGui::Text( "%s", FormatValue( findings.mValue, format ).c_str() );
            ImGui::SameLine();
            ImGui::TextDisabled( "%u, %u", x, y );
        }
        else if ( picture && format.mKind != rhi::FormatKind::Integer ) {
            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "frame_graph_range" ).c_str() ), findings.mLeast, findings.mMost ).c_str() );
        }
        else {
            // The line stays, or everything below would jump.
            ImGui::TextUnformatted( "" );
        }

        DrawPictureOptions( resource );
        ImGui::Spacing();
    }

    auto FrameGraphPanel::DrawPictureOptions( const FGSnapshotResource &resource ) -> void {
        static constexpr f32 kMostStops{ 16.0f };
        static constexpr f32 kNameWidth{ 6.0f };// In font sizes.
        const auto &format{ rhi::GetFormatInfo( resource.mFormat ) };
        const bool isNumber{ format.mKind == rhi::FormatKind::Integer };
        const auto layers{ static_cast<i32>( mPictures->GetFindings().mLayerCount ) };
        const auto name{ []( const cstr key ) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled( "%s", MKT_LOC( key ).c_str() );
            ImGui::SameLine( ImGui::GetFontSize() * kNameWidth );
        } };

        if ( format.mHasGreen && !isNumber ) {
            // All of them, or one alone.
            struct Choice {
                u32 mChannels{};
                imgui::widget::Segment mSegment{};
            };

            eastl::vector<Choice> choices{ { .mChannels = FrameGraphPictureOptions::kAllChannels, .mSegment = { .mName = MKT_LOC( "frame_graph_channels_all" ).c_str() } } };
            const auto add{ [&]( const bool isThere, const u32 channel, const cstr letter ) {
                if ( isThere ) {
                    choices.push_back( { .mChannels = 1u << channel, .mSegment = { .mName = letter } } );
                }
            } };
            add( format.mHasRed, 0, "R" );
            add( format.mHasGreen, 1, "G" );
            add( format.mHasBlue, 2, "B" );
            add( format.mHasAlpha, 3, "A" );

            eastl::vector<imgui::widget::Segment> segments{};
            usize chosen{};

            for ( usize index{}; index < choices.size(); ++index ) {
                segments.push_back( choices[index].mSegment );
                chosen = choices[index].mChannels == mPictureOptions.mChannels ? index : chosen;
            }

            name( "frame_graph_channels" );

            if ( imgui::widget::SegmentedControl( "Channels", segments, chosen ) ) {
                mPictureOptions.mChannels = choices[chosen].mChannels;
            }
        }

        if ( !isNumber ) {
            const auto height{ ImGui::GetFrameHeight() };
            const bool isAutomatic{ !mPictureOptions.mStops };
            auto stops{ mPictureOptions.mStops.value_or( 0.0f ) };
            name( "frame_graph_brightness" );
            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - height - ImGui::GetStyle().ItemSpacing.x );

            if ( ImGui::SliderFloat( "##Brightness", &stops, -kMostStops, kMostStops, isAutomatic ? MKT_LOC( "frame_graph_brightness_found" ).c_str() : "%.1f EV" ) ) {
                mPictureOptions.mStops = stops;
            }

            ImGui::SameLine();

            if ( imgui::widget::ToggleIconButton( "##Automatic", ICON_MD_BRIGHTNESS_AUTO, isAutomatic, { height, height } ) ) {
                mPictureOptions.mStops = isAutomatic ? eastl::optional{ 0.0f } : eastl::nullopt;
            }

            imgui::widget::TooltipText( MKT_LOC( "frame_graph_brightness_found_help" ) );
        }

        if ( resource.mMipCount > 1 ) {
            auto mip{ static_cast<int>( glm::min( mPictureOptions.mMip, resource.mMipCount - 1 ) ) };
            name( "frame_graph_mip" );
            ImGui::SetNextItemWidth( -1.0f );

            if ( ImGui::SliderInt( "##Mip", &mip, 0, static_cast<int>( resource.mMipCount ) - 1, "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
                mPictureOptions.mMip = static_cast<u32>( mip );
            }
        }

        if ( layers > 1 ) {
            auto layer{ glm::min( mPictureOptions.mLayer, layers - 1 ) };
            name( "frame_graph_layer" );
            ImGui::SetNextItemWidth( -1.0f );

            if ( ImGui::SliderInt( "##Layer", &layer, -1, layers - 1, layer < 0 ? MKT_LOC( "frame_graph_layer_all" ).c_str() : "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
                mPictureOptions.mLayer = layer;
            }
        }
    }

    /** Buttons one after another, on as many lines as they need. @p getHelp has the place among them. */
    template<typename GetName, typename GetHelp, typename Press>
    static auto DrawButtons( const cstr titleKey, const eastl::span<const u32> indices, const GetName &getName, const GetHelp &getHelp, const Press &press ) -> void {
        if ( indices.empty() ) {
            return;
        }

        ImGui::Spacing();
        imgui::widget::StrongText( MKT_LOC( titleKey ).c_str() );
        ImGui::PushID( titleKey );
        const auto &style{ ImGui::GetStyle() };
        const auto end{ ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x };
        eastl::optional<u32> pressed{};

        for ( usize place{}; place < indices.size(); ++place ) {
            const auto &name{ getName( indices[place] ) };
            const auto width{ ImGui::CalcTextSize( name.c_str() ).x + style.FramePadding.x * 2.0f };

            if ( place > 0 && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width < end ) {
                ImGui::SameLine();
            }

            ImGui::PushID( static_cast<int>( place ) );

            if ( ImGui::Button( name.c_str(), { glm::min( width, end - ImGui::GetCursorScreenPos().x ), 0.0f } ) ) {
                pressed = indices[place];
            }

            if ( ImGui::IsItemHovered() ) {
                if ( const eastl::string help{ getHelp( place ) }; !help.empty() ) {
                    imgui::widget::TooltipText( help );
                }
            }

            ImGui::PopID();
        }

        ImGui::PopID();

        // At the end: it may change what the names and indices belong to.
        if ( pressed ) {
            press( *pressed );
        }
    }

    auto FrameGraphPanel::DrawResourceButtons( const cstr titleKey, const eastl::span<const u32> resources, const eastl::span<const u32> stages ) -> void {
        DrawButtons( titleKey, resources, [this]( const u32 index ) -> const eastl::string & { return mGraph.mResources[index].mName; },
            [&]( const usize place ) { return place < stages.size() ? DescribeStages( stages[place] ) : eastl::string{}; },
            [this]( const u32 index ) { SelectResource( index ); } );
    }

    auto FrameGraphPanel::DrawPassButtons( const cstr titleKey, const eastl::span<const u32> passes ) -> void {
        DrawButtons( titleKey, passes, [this]( const u32 index ) -> const eastl::string & { return mGraph.mPasses[index].mName; },
            []( usize ) { return eastl::string{}; },
            [this]( const u32 index ) { SelectPass( index ); } );
    }
}// namespace mikoto::editor
