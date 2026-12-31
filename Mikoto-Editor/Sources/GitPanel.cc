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

#include <imgui.h>
#include <imgui_internal.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/utility.h>

#include <Core/DateTime.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Text/LocalizationService.hh>

#include <Theme/PopupStyle.hh>

#include <Diagnostics/MemoryOwners.hh>

#include <Application/EditorState.hh>
#include <Application/GitWidgets.hh>
#include <Application/PreviewImage.hh>

#include <Panels/GitPanel.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using imgui::ThemeColor;

    static constexpr ImVec2 kFirstSize{ 1040.0f, 640.0f };

    // In font sizes.
    static constexpr f32 kWidthWithColumns{ 46.0f };
    static constexpr f32 kListWidth{ 24.0f };
    static constexpr f32 kBranchWidth{ 12.0f };
    static constexpr f32 kMessageHeight{ 4.0f };
    static constexpr f32 kInset{ 0.7f };
    static constexpr f32 kQuestionWidth{ 26.0f };
    static constexpr f32 kSmallText{ 0.86f };
    static constexpr f32 kDotRadius{ 0.3f };
    static constexpr f32 kRowInset{ 0.4f };
    static constexpr f32 kTitleMargin{ 0.2f };
    static constexpr f32 kCardHeight{ 2.5f };
    static constexpr f32 kCardGap{ 0.5f };
    static constexpr f32 kCardInset{ 0.8f };

    static constexpr f32 kListShare{ 0.5f }; // Of the height, when the change is below the list.
    static constexpr f32 kLineOpacity{ 0.16f };
    static constexpr u32 kCommitsPerPage{ 200 };
    static constexpr cstr kQuestionWindow{ "###GitQuestion" };

    static constexpr usize kChangesTab{ 0 };

    using StateLook = eastl::pair<cstr, ThemeColor>;

    static auto GetStateLook( const GitFileState state ) -> StateLook {
        switch ( state ) {
            case GitFileState::eNew:
                return { "git_state_new", ThemeColor::eSuccess };
            case GitFileState::eDeleted:
                return { "git_state_deleted", ThemeColor::eError };
            case GitFileState::eConflict:
                return { "git_state_conflict", ThemeColor::eWarning };
            default:
                return { "git_state_changed", ThemeColor::eAccent };
        }
    }

    static auto SplitPath( const eastl::string &path ) -> eastl::pair<eastl::string, eastl::string> {
        const auto end{ path.rfind( '/' ) };
        return end == eastl::string::npos ? eastl::make_pair( eastl::string{}, path ) : eastl::make_pair( path.substr( 0, end ), path.substr( end + 1 ) );
    }

    // From the project, as the Content Browser shows it.
    static auto GetShownPath( const GitStatus &status, const eastl::string &path ) -> eastl::string {
        return path.size() > status.mPrefix.size() && path.compare( 0, status.mPrefix.size(), status.mPrefix ) == 0 ? path.substr( status.mPrefix.size() ) : path;
    }

    static auto GetDiskPath( const GitStatus &status, const eastl::string &path ) -> filesystem::Path {
        return filesystem::Path{ status.mRoot / filesystem::Path{ path }.GetPathTyped<std::filesystem::path>() };
    }

    static auto FormatTime( const i64 seconds ) -> eastl::string {
        const auto time{ DateTime{ DateTime::kUnixEpochTicks + seconds * DateTime::kTicksPerSecond, DateTimeKind::eUtc }.ToLocalTime() };
        const auto today{ DateTime::Today() };

        if ( time.GetDate() == today ) {
            return string::Format( fmt::runtime( MKT_LOC( "git_today" ).c_str() ), time.ToString( "HH:mm" ) );
        }

        if ( time.GetDate() == today.AddDays( -1.0 ) ) {
            return string::Format( fmt::runtime( MKT_LOC( "git_yesterday" ).c_str() ), time.ToString( "HH:mm" ) );
        }

        return time.ToString( "yyyy-MM-dd HH:mm" );
    }

    static auto ResizeText( ImGuiInputTextCallbackData *data ) -> int {
        auto &text{ *static_cast<eastl::string *>( data->UserData ) };
        text.resize( as<usize>( data->BufTextLen ) );
        data->Buf = text.data();
        return 0;
    }

    static auto DrawTextField( const cstr id, const cstr hintKey, eastl::string &text, const ImGuiInputTextFlags flags = ImGuiInputTextFlags_None ) -> bool {
        ImGui::SetNextItemWidth( -FLT_MIN );
        return ImGui::InputTextWithHint( id, MKT_LOC( hintKey ).c_str(), text.data(), text.capacity() + 1, flags | ImGuiInputTextFlags_CallbackResize, ResizeText, &text );
    }

    // ImGui::InputTextMultiline has no hint; what it calls has.
    static auto DrawMessageField( eastl::string &text, const f32 height ) -> void {
        ImGui::InputTextEx( "##Message", MKT_LOC( "git_message_hint" ).c_str(), text.data(), as<int>( text.capacity() + 1 ), { -FLT_MIN, height },
            ImGuiInputTextFlags_Multiline | ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_WordWrap, ResizeText, &text );
    }

    static auto GetHalfWidth() -> f32 {
        return ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f;
    }

    // Whether the last item can't be used right now is said by its tooltip.
    static auto ExplainObstacle( const EditorState &state ) -> void {
        if ( const auto *obstacle{ GetGitObstacle( state ) }; obstacle && ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
            ImGui::SetTooltip( "%s", MKT_LOC( obstacle ).c_str() );
        }
    }

    GitPanel::GitPanel( const GitPanelCreateInfo &info )
        : Panel{ "Git", "Git", info.mGroup, info.mIsToggleable },
          mState{ info.mState },
          mGit{ info.mGit },
          mDevice{ info.mDevice },
          mCommitCount{ kCommitsPerPage } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MDI_SOURCE_BRANCH, mPanelName );
        mPanelIsVisible = false;
    }

    auto GitPanel::ShowChanges() -> void {
        mTab = kChangesTab;
        Focus();
    }

    auto GitPanel::CanChangeFiles() const -> bool {
        return !mGit->IsBusy() && !GetGitObstacle( *mState );
    }

    auto GitPanel::CountTicked() const -> usize {
        const auto &files{ mGit->GetStatus().mFiles };
        return as<usize>( eastl::count_if( files.begin(), files.end(), [this]( const GitFile &file ) { return mUnticked.find( file.mPath ) == mUnticked.end(); } ) );
    }

    auto GitPanel::FindPickedFile() const -> const GitFile * {
        const auto &files{ mGit->GetStatus().mFiles };
        const auto found{ eastl::find_if( files.begin(), files.end(), [this]( const GitFile &file ) { return file.mPath == mPickedFile; } ) };
        return found != files.end() ? found : files.empty() ? nullptr : files.begin();
    }

    auto GitPanel::OnRender( f32 ) -> void {
        if ( !mPanelIsVisible ) {
            mGit->SetPanelVisible( false );
            return;
        }

        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );
        const bool isShown{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) };
        mGit->SetPanelVisible( isShown );

        if ( isShown ) {
            mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
            mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );

            // The message goes once its commit is there.
            if ( mIsCommitting && !mGit->IsBusy() ) {
                mIsCommitting = false;

                if ( mGit->GetCommandCount() != mCommitStart ) {
                    mMessage.clear();
                }
            }

            DrawContents();
            DrawQuestion();
        }

        ImGui::End();
    }

    auto GitPanel::DrawContents() -> void {
        const auto &status{ mGit->GetStatus() };

        switch ( status.mState ) {
            case GitState::eReady:
                break;
            case GitState::eNotInstalled:
                DrawGitMissing( *mGit );
                return;
            case GitState::eNoRepository:
                DrawProblem();
                DrawCreation();
                return;
            case GitState::eUnreadable:
                ImGui::TextWrapped( "%s", MKT_LOC( "git_unreadable" ).c_str() );
                ImGui::Spacing();
                ImGui::TextWrapped( "%s", status.mProblem.c_str() );
                ImGui::Spacing();

                {
                    const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetFieldPadding() };

                    if ( ImGui::Button( MKT_LOC( "git_check_again" ).c_str() ) ) {
                        mGit->Refresh();
                    }
                }

                return;
            default:
                ImGui::TextDisabled( "%s", MKT_LOC( status.mState == GitState::eNoProject ? "git_no_project" : "git_reading" ).c_str() );
                return;
        }

        DrawToolbar();
        DrawProblem();
        DrawUnfinished();

        // The list goes from edge to edge.
        const auto unit{ ImGui::GetFontSize() };
        const auto room{ ImGui::GetContentRegionAvail() };
        const bool hasColumns{ room.x >= kWidthWithColumns * unit };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 0.0f, 0.0f } };
        const ImVec2 size{ hasColumns ? kListWidth * unit : room.x, hasColumns ? room.y : room.y * kListShare };
        DrawList( size );

        if ( hasColumns ) {
            ImGui::SameLine();
        }

        DrawDetails();
    }

    auto GitPanel::DrawCreation() -> void {
        ImGui::TextWrapped( "%s", MKT_LOC( "git_no_repository" ).c_str() );
        ImGui::TextWrapped( "%s", MKT_LOC( "git_repository_help" ).c_str() );
        ImGui::Spacing();
        DrawGitCreation( *mGit, mCreation );
        ImGui::Spacing();
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetFieldPadding() };
        ImGui::BeginDisabled( mGit->IsBusy() );

        if ( imgui::widget::AccentButton( MKT_LOC( "git_make_repository" ).c_str() ) ) {
            const auto *installation{ mGit->GetInstallation() };
            auto creation{ mCreation };
            creation.mKeepsLargeFiles &= installation && installation->mHasLargeFiles;
            mGit->Create( creation );
        }

        ImGui::EndDisabled();
    }

    // =================================================
    // Above the list
    // =================================================
    auto GitPanel::DrawToolbar() -> void {
        const ImVec2 padding{ imgui::widget::GetFieldPadding().x, imgui::widget::GetToolbarPadding().y };
        const imgui::ImGuiScopedStyleVar framePadding{ ImGuiStyleVar_FramePadding, padding };

        if ( imgui::widget::BeginStrip( "Toolbar", {}, ImGui::GetStyle().WindowPadding, ImGuiChildFlags_AutoResizeY ) ) {
            const auto unit{ ImGui::GetFontSize() };
            const bool isWide{ ImGui::GetContentRegionAvail().x > kWidthWithColumns * unit * 0.6f };

            if ( isWide ) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled( "%s", MKT_LOC( "git_branch" ).c_str() );
                ImGui::SameLine();
            }

            DrawBranches( isWide ? kBranchWidth * unit : ImGui::GetContentRegionAvail().x * 0.35f );
            ImGui::SameLine();
            DrawServerButtons();
            DrawLastCheck();
        }

        ImGui::EndChild();
    }

    auto GitPanel::DrawBranches( const f32 width ) -> void {
        const auto &status{ mGit->GetStatus() };
        const auto &shown{ status.ShowsOlderVersion() ? MKT_LOC( "git_older_version" ) : status.mBranch };
        const auto *obstacle{ GetGitObstacle( *mState ) };
        ImGui::SetNextItemWidth( width );
        ImGui::BeginDisabled( mGit->IsBusy() || status.mOperation != GitOperation::eNone );

        if ( imgui::widget::BeginDropdown( "##Branch", shown.c_str() ) ) {
            if ( obstacle ) {
                ImGui::TextDisabled( "%s", MKT_LOC( obstacle ).c_str() );
            }

            ImGui::BeginDisabled( obstacle != nullptr );

            for ( const auto &branch: status.mBranches ) {
                if ( ImGui::Selectable( branch.c_str(), branch == status.mBranch ) && branch != status.mBranch ) {
                    mGit->SwitchTo( branch );
                }
            }

            ImGui::Separator();

            if ( ImGui::Selectable( MKT_LOC( "git_new_branch" ).c_str() ) ) {
                Ask( Question::eBranch );
            }

            ImGui::EndDisabled();
            ImGui::EndCombo();
        }

        ImGui::EndDisabled();
    }

    auto GitPanel::DrawServerButtons() -> void {
        const auto &status{ mGit->GetStatus() };

        if ( status.mRemotes.empty() ) {
            ImGui::BeginDisabled( mGit->IsBusy() );

            if ( ImGui::Button( MKT_LOC( "git_connect" ).c_str() ) ) {
                Ask( Question::eServer );
            }

            ImGui::EndDisabled();
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "git_connect_help" ).c_str() );
            return;
        }

        const bool isOnBranch{ !status.mBranch.empty() && status.mOperation == GitOperation::eNone };
        ImGui::BeginDisabled( !isOnBranch || !CanChangeFiles() );

        if ( ImGui::Button( ( GetGitLabel( "git_pull", status.mToPull ) + "###Pull" ).c_str() ) ) {
            mGit->Pull();
        }

        ImGui::EndDisabled();
        ExplainObstacle( *mState );
        ImGui::SameLine();
        ImGui::BeginDisabled( !isOnBranch || mGit->IsBusy() || status.mCommit.empty() );

        if ( ImGui::Button( ( GetGitLabel( "git_push", status.mToPush ) + "###Push" ).c_str() ) ) {
            mGit->Push();
        }

        ImGui::EndDisabled();
    }

    // When the server was last asked for new commits, and a button to ask again.
    auto GitPanel::DrawLastCheck() -> void {
        const auto &status{ mGit->GetStatus() };

        if ( status.mRemotes.empty() ) {
            return;
        }

        eastl::string text{ MKT_LOC( "git_never_checked" ) };

        if ( status.mLastFetch ) {
            const auto minutes{ std::chrono::duration_cast<std::chrono::minutes>( std::filesystem::file_time_type::clock::now() - *status.mLastFetch ).count() };
            const auto hours{ minutes / 60 };
            const auto days{ hours / 24 };
            text = minutes < 1 ? MKT_LOC( "git_checked_now" )
                   : hours < 1 ? string::Format( fmt::runtime( MKT_LOC( "git_checked_minutes" ).c_str() ), minutes )
                   : days < 1  ? string::Format( fmt::runtime( MKT_LOC( "git_checked_hours" ).c_str() ), hours )
                               : string::Format( fmt::runtime( MKT_LOC( "git_checked_days" ).c_str() ), days );
        }

        const auto side{ ImGui::GetFrameHeight() };
        const auto spacing{ ImGui::GetStyle().ItemSpacing.x };
        const auto width{ ImGui::CalcTextSize( text.c_str() ).x };
        ImGui::SameLine();
        const auto start{ ImGui::GetCursorPos() };
        const auto end{ start.x + ImGui::GetContentRegionAvail().x };

        if ( end - start.x > width + side + spacing * 2.0f ) {
            ImGui::SetCursorPos( { end - side - spacing - width, start.y } );
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled( "%s", text.c_str() );
            ImGui::SameLine();
        }

        ImGui::SetCursorPos( { glm::max( start.x, end - side ), start.y } );
        ImGui::BeginDisabled( mGit->IsBusy() );

        if ( imgui::widget::IconButton( "##Fetch", ICON_MD_REFRESH, { side, side } ) ) {
            mGit->Fetch();
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "git_fetch_help" ).c_str() );
    }

    auto GitPanel::DrawProblem() -> void {
        const auto &problem{ mGit->GetProblem() };

        if ( problem.empty() ) {
            return;
        }

        const auto side{ ImGui::GetFrameHeight() };

        if ( imgui::widget::BeginStrip( "Problem", {}, ImGui::GetStyle().WindowPadding, ImGuiChildFlags_AutoResizeY ) ) {
            const auto start{ ImGui::GetCursorPos() };
            const auto width{ ImGui::GetContentRegionAvail().x };
            const imgui::ImGuiScopedColor color{ ImGuiCol_Text, imgui::GetColor( ThemeColor::eWarning ) };
            ImGui::PushTextWrapPos( start.x + width - side - ImGui::GetStyle().ItemSpacing.x );
            ImGui::TextUnformatted( problem.c_str() );
            ImGui::PopTextWrapPos();

            // What git says is often needed for a search.
            if ( ImGui::BeginPopupContextItem( "##ProblemMenu" ) ) {
                if ( imgui::widget::MenuItem( MKT_LOC( "git_copy" ).c_str() ) ) {
                    ImGui::SetClipboardText( problem.c_str() );
                }

                ImGui::EndPopup();
            }

            const auto after{ ImGui::GetCursorPos() };
            ImGui::SetCursorPos( { start.x + width - side, start.y } );

            if ( imgui::widget::IconButton( "##CloseProblem", ICON_MD_CLOSE, { side, side } ) ) {
                mGit->ClearProblem();
            }

            ImGui::SetCursorPos( { after.x, glm::max( after.y, ImGui::GetCursorPosY() ) } );
            ImGui::Dummy( {} );
        }

        ImGui::EndChild();
    }

    // An older version on the disk, or a pull that waits for decisions: what it is and the ways out of it.
    auto GitPanel::DrawUnfinished() -> void {
        const auto &status{ mGit->GetStatus() };
        const bool isMerging{ status.mOperation != GitOperation::eNone };

        if ( !isMerging && !status.ShowsOlderVersion() ) {
            return;
        }

        if ( imgui::widget::BeginStrip( "Unfinished", {}, ImGui::GetStyle().WindowPadding, ImGuiChildFlags_AutoResizeY ) ) {
            const auto conflicts{ as<usize>( eastl::count_if( status.mFiles.begin(), status.mFiles.end(), []( const GitFile &file ) { return file.mState == GitFileState::eConflict; } ) ) };
            const auto text{ !isMerging      ? MKT_LOC( "git_older_version_help" )
                             : conflicts > 0 ? string::Format( fmt::runtime( MKT_LOC( "git_conflicts" ).c_str() ), conflicts )
                                             : MKT_LOC( "git_conflicts_solved" ) };
            ImGui::TextWrapped( "%s", text.c_str() );
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };

            if ( isMerging ) {
                ImGui::BeginDisabled( conflicts > 0 || !CanChangeFiles() );

                if ( ImGui::Button( MKT_LOC( "git_finish_pull" ).c_str() ) ) {
                    mGit->FinishMerge();
                }

                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled( !CanChangeFiles() );

                if ( ImGui::Button( MKT_LOC( "git_abort_pull" ).c_str() ) ) {
                    mGit->AbortMerge();
                }

                ImGui::EndDisabled();
                ExplainObstacle( *mState );
            }
            else {
                ImGui::BeginDisabled( !CanChangeFiles() );

                if ( ImGui::Button( string::Format( fmt::runtime( MKT_LOC( "git_back_to" ).c_str() ), status.mPreviousBranch.c_str() ).c_str() ) ) {
                    mGit->SwitchTo( status.mPreviousBranch );
                }

                ExplainObstacle( *mState );
                ImGui::SameLine();

                if ( ImGui::Button( MKT_LOC( "git_branch_from_here" ).c_str() ) ) {
                    Ask( Question::eBranch );
                }

                ImGui::EndDisabled();
            }
        }

        ImGui::EndChild();
    }

    // =================================================
    // The list
    // =================================================
    auto GitPanel::DrawList( const ImVec2 &size ) -> void {
        // The parts inside have the usual distances again.
        if ( ImGui::BeginChild( "List", size ) ) {
            const eastl::array<cstr, 2> tabs{ MKT_LOC( "git_changes" ).c_str(), MKT_LOC( "git_history" ).c_str() };
            ( void )imgui::widget::TabStrip( "Tabs", tabs, mTab );
            mHeadHeight = ImGui::GetItemRectSize().y;

            if ( mTab == kChangesTab ) {
                DrawFiles();
            }
            else {
                DrawHistory();
            }
        }

        ImGui::EndChild();
    }

    auto GitPanel::DrawFiles() -> void {
        const auto &status{ mGit->GetStatus() };
        const auto unit{ ImGui::GetFontSize() };
        const auto &style{ ImGui::GetStyle() };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 0.5f * unit, 0.4f * unit } };
        const auto inset{ kInset * unit };
        const auto buttonHeight{ unit + imgui::widget::GetFieldPadding().y * 2.0f };
        const auto boxHeight{ kMessageHeight * unit + buttonHeight + style.ItemSpacing.y + inset * 2.0f };
        const auto room{ ImGui::GetContentRegionAvail().y };

        // With little room the list keeps at least two files.
        const auto listHeight{ glm::max( room - boxHeight, unit * 6.0f ) };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ inset, 0.5f * inset } };

        if ( ImGui::BeginChild( "Files", { 0.0f, listHeight }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            if ( status.mFiles.empty() ) {
                ImGui::TextWrapped( "%s", MKT_LOC( "git_no_changes" ).c_str() );
            }
            else {
                const imgui::ImGuiScopedStyleVar tickPadding{ ImGuiStyleVar_FramePadding, imgui::widget::GetTickPadding() };
                const auto count{ CountTicked() };
                bool isEverything{ count == status.mFiles.size() };
                ImGui::SetCursorPos( { ImGui::GetCursorPosX() + kRowInset * unit, ImGui::GetCursorPosY() + kRowInset * unit } );

                if ( imgui::widget::CheckBox( "##Everything", isEverything ) ) {
                    mUnticked.clear();

                    if ( !isEverything ) {
                        for ( const auto &file: status.mFiles ) {
                            mUnticked.insert( file.mPath );
                        }
                    }
                }

                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "git_ticked" ).c_str() ), count, status.mFiles.size() ).c_str() );
                ImGui::Spacing();

                ImGuiListClipper clipper{};
                clipper.Begin( as<int>( status.mFiles.size() ) );

                while ( clipper.Step() ) {
                    for ( auto index{ clipper.DisplayStart }; index < clipper.DisplayEnd; ++index ) {
                        DrawFile( status.mFiles[as<usize>( index )] );
                    }
                }
            }
        }

        ImGui::EndChild();

        const imgui::ImGuiScopedStyleVar fieldPadding{ ImGuiStyleVar_FramePadding, imgui::widget::GetFieldPadding() };

        if ( imgui::widget::BeginStrip( "Commit", {}, { inset, inset } ) ) {
            if ( status.mUserName.empty() || status.mUserEmail.empty() ) {
                DrawUserBox();
            }
            else {
                DrawCommitBox();
            }
        }

        ImGui::EndChild();
    }

    auto GitPanel::DrawFile( const GitFile &file ) -> void {
        const auto unit{ ImGui::GetFontSize() };
        const auto &style{ ImGui::GetStyle() };
        const auto height{ unit * ( 1.0f + kSmallText ) + style.ItemSpacing.y * 1.5f };
        const auto *picked{ FindPickedFile() };
        ImGui::PushID( file.mPath.c_str() );

        const auto start{ ImGui::GetCursorPos() };
        const auto corner{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto inset{ kRowInset * unit };
        const imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_SelectableRounding, style.FrameRounding };

        if ( ImGui::Selectable( "##File", picked && picked->mPath == file.mPath, ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick, { 0.0f, height } ) ) {
            mPickedFile = file.mPath;

            if ( ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
                OpenFile( file );
            }
        }

        const auto after{ ImGui::GetCursorPos() };
        const auto box{ ImGui::GetFrameHeight() };
        ImGui::SetCursorPos( { start.x + inset, start.y + ( height - box ) * 0.5f } );
        bool isTicked{ mUnticked.find( file.mPath ) == mUnticked.end() };

        if ( imgui::widget::CheckBox( "##Tick", isTicked ) ) {
            if ( isTicked ) {
                mUnticked.erase( file.mPath );
            }
            else {
                mUnticked.insert( file.mPath );
            }
        }

        // The name over its folder, and at the right end what happened to it.
        const auto [folder, name]{ SplitPath( GetShownPath( mGit->GetStatus(), file.mPath ) ) };
        const auto look{ GetStateLook( file.mState ) };
        const auto &state{ MKT_LOC( look.first ) };
        auto *font{ ImGui::GetFont() };
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto smallText{ unit * kSmallText };
        const auto stateWidth{ font->CalcTextSizeA( smallText, FLT_MAX, 0.0f, state.c_str() ).x };
        const auto left{ corner.x + inset + box + style.ItemSpacing.x };
        const auto right{ corner.x + width - stateWidth - inset };
        const auto top{ corner.y + ( height - unit - ( folder.empty() ? 0.0f : smallText ) ) * 0.5f };
        draw->AddText( font, smallText, { right, corner.y + ( height - smallText ) * 0.5f }, imgui::GetColorU32( look.second ), state.c_str() );
        draw->PushClipRect( { left, corner.y }, { right - style.ItemSpacing.x, corner.y + height }, true );
        draw->AddText( font, unit, { left, top - 1.0f }, ImGui::GetColorU32( ImGuiCol_Text ), name.c_str() );
        draw->AddText( font, smallText, { left, top + unit + 1.0f }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), folder.c_str() );
        draw->PopClipRect();

        // An item has to follow, and it brings the distance to the next row with it.
        ImGui::SetCursorPos( { after.x, after.y - style.ItemSpacing.y } );
        ImGui::Dummy( {} );
        ImGui::PopID();
    }

    auto GitPanel::DrawCommitBox() -> void {
        const auto &status{ mGit->GetStatus() };
        const auto row{ ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y };
        DrawMessageField( mMessage, glm::max( ImGui::GetContentRegionAvail().y - row, ImGui::GetFrameHeight() ) );

        const bool canCommit{ !mMessage.empty() && CountTicked() > 0 && !mGit->IsBusy() && !status.ShowsOlderVersion() && !status.HasConflicts() && status.mOperation != GitOperation::eRebase };
        const ImVec2 size{ GetHalfWidth(), 0.0f };
        ImGui::BeginDisabled( !canCommit );

        if ( ImGui::Button( MKT_LOC( "git_commit" ).c_str(), size ) ) {
            Commit( false );
        }

        ImGui::EndDisabled();

        // What isn't saved yet doesn't get into the commit.
        if ( mState->mHasUnsavedChanges && ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
            ImGui::SetTooltip( "%s", MKT_LOC( "git_unsaved" ).c_str() );
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !canCommit || status.mRemotes.empty() );

        if ( ImGui::Button( MKT_LOC( "git_commit_push" ).c_str(), size ) ) {
            Commit( true );
        }

        ImGui::EndDisabled();
    }

    // Git doesn't commit without a name.
    auto GitPanel::DrawUserBox() -> void {
        ImGui::TextUnformatted( MKT_LOC( "git_who" ).c_str() );
        imgui::widget::TooltipText( MKT_LOC( "git_who_help" ) );
        const auto width{ GetHalfWidth() };
        const auto field{ [width]( const cstr id, const cstr hintKey, eastl::string &text ) -> void {
            ImGui::SetNextItemWidth( width );
            ImGui::InputTextWithHint( id, MKT_LOC( hintKey ).c_str(), text.data(), text.capacity() + 1, ImGuiInputTextFlags_CallbackResize, ResizeText, &text );
        } };

        field( "##Name", "git_name", mUserName );
        ImGui::SameLine();
        field( "##Email", "git_email", mUserEmail );
        ImGui::BeginDisabled( mUserName.empty() || mUserEmail.empty() || mGit->IsBusy() );

        if ( ImGui::Button( MKT_LOC( "git_use_name" ).c_str(), { -FLT_MIN, 0.0f } ) ) {
            mGit->SetUser( mUserName, mUserEmail );
        }

        ImGui::EndDisabled();
    }

    auto GitPanel::DrawHistory() -> void {
        const auto &commits{ mGit->GetHistory( mCommitCount ) };
        const auto &status{ mGit->GetStatus() };
        const auto unit{ ImGui::GetFontSize() };
        const auto inset{ kInset * unit };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 0.5f * unit, 0.4f * unit } };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ inset, 0.5f * inset } };

        const imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_SelectableRounding, ImGui::GetStyle().FrameRounding };
        const imgui::ImGuiScopedStyleVar fieldPadding{ ImGuiStyleVar_FramePadding, imgui::widget::GetFieldPadding() };

        if ( !ImGui::BeginChild( "Commits", {}, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            ImGui::EndChild();
            return;
        }

        if ( commits.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( status.mCommit.empty() ? "git_no_commits" : "git_reading" ).c_str() );
        }

        auto *font{ ImGui::GetFont() };
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto smallText{ unit * kSmallText };
        const auto gap{ ImGui::GetStyle().ItemSpacing };
        const auto height{ unit + smallText + gap.y * 1.5f };
        ImGuiListClipper clipper{};
        clipper.Begin( as<int>( commits.size() ) );

        while ( clipper.Step() ) {
            for ( auto index{ clipper.DisplayStart }; index < clipper.DisplayEnd; ++index ) {
                const auto &commit{ commits[as<usize>( index )] };
                const bool isPicked{ mPickedCommit.empty() ? index == 0 : commit.mID == mPickedCommit };
                const auto corner{ ImGui::GetCursorScreenPos() };
                const auto width{ ImGui::GetContentRegionAvail().x };
                ImGui::PushID( index );

                if ( ImGui::Selectable( "##Commit", isPicked, ImGuiSelectableFlags_None, { 0.0f, height } ) ) {
                    mPickedCommit = commit.mID;
                    mPickedCommitFile.clear();
                }

                ImGui::PopID();

                // A ring is a commit that no server has yet.
                const ImVec2 dot{ corner.x + unit * 0.6f, corner.y + height * 0.5f };
                const auto ink{ commit.mIsLocal ? imgui::GetColorU32( ThemeColor::eAccent ) : ImGui::GetColorU32( ImGuiCol_TextDisabled ) };

                if ( commit.mIsLocal ) {
                    draw->AddCircle( dot, kDotRadius * unit, ink, 0, 2.0f );
                }
                else {
                    draw->AddCircleFilled( dot, kDotRadius * unit, ink );
                }

                const auto &mark{ commit.mIsLocal ? MKT_LOC( "git_to_push" ) : eastl::string{} };
                const auto markWidth{ font->CalcTextSizeA( smallText, FLT_MAX, 0.0f, mark.c_str() ).x };
                const auto left{ corner.x + unit * 1.4f };
                const auto right{ corner.x + width - markWidth - gap.x * 0.5f };
                const auto top{ corner.y + ( height - unit - smallText ) * 0.5f };
                draw->AddText( font, smallText, { right, corner.y + ( height - smallText ) * 0.5f }, ink, mark.c_str() );

                const auto author{ commit.mEmail == status.mUserEmail ? MKT_LOC( "git_you" ) : commit.mAuthor };
                draw->PushClipRect( { left, corner.y }, { right - gap.x, corner.y + height }, true );
                draw->AddText( font, unit, { left, top - 1.0f }, ImGui::GetColorU32( ImGuiCol_Text ), commit.mTitle.c_str() );
                draw->AddText( font, smallText, { left, top + unit + 1.0f }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), string::Format( "{}, {}", author.c_str(), FormatTime( commit.mTime ).c_str() ).c_str() );
                draw->PopClipRect();
            }
        }

        if ( commits.size() >= mCommitCount && ImGui::Button( MKT_LOC( "git_show_more" ).c_str(), { -FLT_MIN, 0.0f } ) ) {
            mCommitCount += kCommitsPerPage;
        }

        ImGui::EndChild();
    }

    // =================================================
    // What changed
    // =================================================
    auto GitPanel::DrawDetails() -> void {
        const auto unit{ ImGui::GetFontSize() };

        if ( ImGui::BeginChild( "Details", {} ) ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 0.5f * unit, 0.4f * unit } };

            if ( mTab == kChangesTab ) {
                DrawChangedFile();
            }
            else {
                DrawPickedCommit();
            }
        }

        ImGui::EndChild();
    }

    // A strip with a title, and room for buttons at its right end.
    static auto BeginTitle( const eastl::string &title, const f32 height, const f32 buttonsWidth ) -> bool {
        const auto padding{ glm::max( 0.0f, ( height - ImGui::GetFrameHeight() ) * 0.5f ) };

        if ( !imgui::widget::BeginStrip( "Title", { 0.0f, height }, { kInset * ImGui::GetFontSize(), padding } ) ) {
            return false;
        }

        const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };

        if ( ImGui::BeginChild( "Name", { glm::max( 1.0f, ImGui::GetContentRegionAvail().x - buttonsWidth ), ImGui::GetFrameHeight() }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground ) ) {
            ImGui::AlignTextToFramePadding();
            imgui::widget::StrongText( title.c_str() );
        }

        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::SetCursorPosX( end - buttonsWidth );
        return true;
    }

    // Its buttons are nearly as high as the strip.
    static auto GetTitlePadding( const f32 height ) -> ImVec2 {
        const auto unit{ ImGui::GetFontSize() };
        return { imgui::widget::GetFieldPadding().x, glm::max( ImGui::GetStyle().FramePadding.y, glm::floor( ( height - unit ) * 0.5f - kTitleMargin * unit ) ) };
    }

    static auto GetButtonsWidth( const std::initializer_list<cstr> texts ) -> f32 {
        const auto &style{ ImGui::GetStyle() };
        f32 width{};

        for ( const auto *text: texts ) {
            width += ImGui::CalcTextSize( text ).x + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
        }

        return width;
    }

    auto GitPanel::DrawChangedFile() -> void {
        const auto *file{ FindPickedFile() };

        if ( !file ) {
            return;
        }

        const auto &status{ mGit->GetStatus() };
        const auto &undo{ MKT_LOC( "git_undo" ) };
        const auto &open{ MKT_LOC( "git_open" ) };
        const bool canUndo{ file->mState != GitFileState::eConflict };
        const imgui::ImGuiScopedStyleVar titlePadding{ ImGuiStyleVar_FramePadding, GetTitlePadding( mHeadHeight ) };

        if ( BeginTitle( SplitPath( file->mPath ).second, mHeadHeight, GetButtonsWidth( { undo.c_str(), open.c_str() } ) ) ) {
            ImGui::BeginDisabled( !canUndo || !CanChangeFiles() );

            if ( ImGui::Button( undo.c_str() ) ) {
                Ask( Question::eUndo, file->mPath );
            }

            ImGui::EndDisabled();
            ExplainObstacle( *mState );
            ImGui::SameLine();
            ImGui::BeginDisabled( file->mState == GitFileState::eDeleted );

            if ( ImGui::Button( open.c_str() ) ) {
                OpenFile( *file );
            }

            ImGui::EndDisabled();
        }

        ImGui::EndChild();
        DrawChange( { .mFile = *file, .mBefore = status.mCommit.empty() ? eastl::string{} : eastl::string{ "HEAD" } } );
    }

    auto GitPanel::DrawPickedCommit() -> void {
        const auto &commits{ mGit->GetHistory( mCommitCount ) };
        const auto found{ eastl::find_if( commits.begin(), commits.end(), [this]( const GitCommit &commit ) { return commit.mID == mPickedCommit; } ) };

        if ( commits.empty() ) {
            return;
        }

        // By value: a newer history can take the place of this one below.
        const auto commit{ found == commits.end() ? commits.front() : *found };
        const auto &status{ mGit->GetStatus() };
        const auto &show{ MKT_LOC( "git_show_version" ) };
        const auto &branch{ MKT_LOC( "git_branch_from_here" ) };
        const auto unit{ ImGui::GetFontSize() };
        const imgui::ImGuiScopedStyleVar titlePadding{ ImGuiStyleVar_FramePadding, GetTitlePadding( mHeadHeight ) };

        if ( BeginTitle( commit.mTitle, mHeadHeight, GetButtonsWidth( { show.c_str(), branch.c_str() } ) ) ) {
            const bool isBusy{ !CanChangeFiles() || status.mOperation != GitOperation::eNone };
            ImGui::BeginDisabled( isBusy || commit.mID == status.mCommit );

            if ( ImGui::Button( show.c_str() ) ) {
                mGit->Show( commit.mID );
            }

            ImGui::EndDisabled();
            ExplainObstacle( *mState );
            ImGui::SameLine();
            ImGui::BeginDisabled( isBusy );

            if ( ImGui::Button( branch.c_str() ) ) {
                Ask( Question::eBranch, commit.mID );
            }

            ImGui::EndDisabled();
            ExplainObstacle( *mState );
        }

        ImGui::EndChild();

        const auto &files{ mGit->GetCommitFiles( commit ) };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ kInset * unit, kInset * unit } };
        const auto rows{ glm::min( as<f32>( files.size() ), 6.0f ) };
        const auto textHeight{ commit.mText.empty() ? 0.0f : ImGui::CalcTextSize( commit.mText.c_str(), nullptr, false, ImGui::GetContentRegionAvail().x - kInset * unit * 2.0f ).y };
        const auto wanted{ ImGui::GetTextLineHeightWithSpacing() * ( rows + 1.5f ) + textHeight + kInset * unit * 2.0f };
        const GitFile *picked{};

        if ( ImGui::BeginChild( "CommitFiles", { 0.0f, glm::min( wanted, ImGui::GetContentRegionAvail().y * 0.6f ) }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            ImGui::TextDisabled( "%s, %s, %.8s", commit.mAuthor.c_str(), FormatTime( commit.mTime ).c_str(), commit.mID.c_str() );

            if ( !commit.mText.empty() ) {
                ImGui::TextWrapped( "%s", commit.mText.c_str() );
            }

            ImGui::Spacing();
            ImGuiListClipper clipper{};
            clipper.Begin( as<int>( files.size() ) );

            while ( clipper.Step() ) {
                for ( auto index{ clipper.DisplayStart }; index < clipper.DisplayEnd; ++index ) {
                    const auto &file{ files[as<usize>( index )] };
                    const auto look{ GetStateLook( file.mState ) };
                    const auto &state{ MKT_LOC( look.first ) };
                    const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
                    const bool isPicked{ mPickedCommitFile.empty() ? index == 0 : file.mPath == mPickedCommitFile };

                    if ( ImGui::Selectable( GetShownPath( status, file.mPath ).c_str(), isPicked, ImGuiSelectableFlags_AllowOverlap ) ) {
                        mPickedCommitFile = file.mPath;
                    }

                    ImGui::SameLine( end - ImGui::CalcTextSize( state.c_str() ).x );
                    ImGui::TextColored( imgui::GetColor( look.second ), "%s", state.c_str() );
                }
            }
        }

        ImGui::EndChild();

        for ( const auto &file: files ) {
            if ( !picked || file.mPath == mPickedCommitFile ) {
                picked = &file;
            }
        }

        if ( picked ) {
            ImGui::Separator();
            DrawChange( { .mFile = *picked, .mBefore = commit.mParent, .mAfter = commit.mID } );
        }
    }

    auto GitPanel::DrawChange( const GitComparison &comparison ) -> void {
        const auto *change{ mGit->GetChange( comparison ) };
        const auto unit{ ImGui::GetFontSize() };
        const bool hasLines{ change && change->mKind == GitChangeKind::eLines };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ hasLines ? 0.0f : kInset * unit, kInset * unit } };

        if ( ImGui::BeginChild( "Change", {}, ImGuiChildFlags_AlwaysUseWindowPadding, hasLines ? ImGuiWindowFlags_HorizontalScrollbar : ImGuiWindowFlags_None ) ) {
            if ( !change ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "git_reading" ).c_str() );
            }
            else if ( comparison.mFile.mState == GitFileState::eConflict ) {
                DrawConflict( comparison.mFile );
            }
            else {
                switch ( change->mKind ) {
                    case GitChangeKind::eValues:
                        DrawValues( *change, comparison.mAfter.empty() );
                        break;
                    case GitChangeKind::eLines:
                        DrawLines( *change );
                        break;
                    case GitChangeKind::ePictures:
                        DrawPictures( *change );
                        break;
                    default:
                        DrawNote( *change );
                        break;
                }

                if ( change->mIsCut ) {
                    ImGui::TextDisabled( "%s", MKT_LOC( "git_cut" ).c_str() );
                }
            }
        }

        ImGui::EndChild();
    }

    static auto DescribeActors( const GitFileChange &change ) -> eastl::string {
        const eastl::array<eastl::pair<cstr, usize>, 3> counts{
            eastl::pair<cstr, usize>{ "git_actors_changed", change.mChangedActors },
            eastl::pair<cstr, usize>{ "git_actors_new", change.mNewActors },
            eastl::pair<cstr, usize>{ "git_actors_deleted", change.mDeletedActors },
        };
        eastl::string text{};

        for ( const auto &[key, count]: counts ) {
            if ( count > 0 ) {
                text += ( text.empty() ? "" : ", " ) + string::Format( fmt::runtime( MKT_LOC( key ).c_str() ), count );
            }
        }

        return text;
    }

    auto GitPanel::DrawValues( const GitFileChange &change, const bool isOnDisk ) -> void {
        // Actors can be selected while their scene is the open one.
        const bool isOpen{ isOnDisk && mState->mActiveScene && GetDiskPath( mGit->GetStatus(), change.mFile.mPath ) == mState->mActiveScenePath };
        const auto actors{ DescribeActors( change ) };

        if ( !actors.empty() ) {
            ImGui::TextDisabled( "%s", string::Format( "{}{}", actors.c_str(), isOpen ? MKT_LOC( "git_click_selects" ).c_str() : "" ).c_str() );
            ImGui::Spacing();
        }

        const bool hasActors{ !actors.empty() };

        // Each value is a card. The rows bring their height with them, and only their first and last text keeps away from the edge.
        const auto unit{ ImGui::GetFontSize() };
        const auto cardHeight{ glm::floor( kCardHeight * unit ) };
        const auto cardGap{ glm::floor( kCardGap * unit ) };
        const auto textTop{ ( cardHeight - unit ) * 0.5f };
        const imgui::ImGuiScopedStyleVar cellPadding{ ImGuiStyleVar_CellPadding, ImVec2{ kCardInset * unit, 0.0f } };

        if ( !ImGui::BeginTable( "Values", hasActors ? 3 : 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_NoBordersInBody | ImGuiTableFlags_Resizable | ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        if ( hasActors ) {
            ImGui::TableSetupColumn( "Actor", ImGuiTableColumnFlags_None, 0.24f );
        }

        ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_None, 0.3f );
        ImGui::TableSetupColumn( "Change", ImGuiTableColumnFlags_None, 0.46f );
        ImGuiListClipper clipper{};
        clipper.Begin( as<int>( change.mValues.size() ), cardHeight + cardGap );

        while ( clipper.Step() ) {
            for ( auto index{ clipper.DisplayStart }; index < clipper.DisplayEnd; ++index ) {
                const auto &value{ change.mValues[as<usize>( index )] };
                const bool isFirst{ index == 0 || change.mValues[as<usize>( index ) - 1].mActorID != value.mActorID };
                ImGui::PushID( index );
                ImGui::TableNextRow( ImGuiTableRowFlags_None, cardHeight + cardGap );
                ImGui::TableNextColumn();
                const auto rowTop{ ImGui::GetCursorPosY() };

                // Below the texts, over all columns.
                const auto *table{ ImGui::GetCurrentTable() };
                const ImVec2 cardMinimum{ table->OuterRect.Min.x, ImGui::GetCursorScreenPos().y };
                const ImVec2 cardMaximum{ table->OuterRect.Max.x, cardMinimum.y + cardHeight };
                const bool canSelect{ hasActors && isOpen && value.mActorID != 0 && value.mState != GitFileState::eDeleted };
                bool isHovered{};

                if ( canSelect ) {
                    ImGui::PushStyleColor( ImGuiCol_Header, ImVec4{} );
                    ImGui::PushStyleColor( ImGuiCol_HeaderHovered, ImVec4{} );
                    ImGui::PushStyleColor( ImGuiCol_HeaderActive, ImVec4{} );

                    if ( ImGui::Selectable( "##Actor", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, { 0.0f, cardHeight } ) ) {
                        mState->SelectEntities( { value.mActorID } );
                    }

                    ImGui::PopStyleColor( 3 );
                    isHovered = ImGui::IsItemHovered();
                    imgui::SetCursorHandOnLastItemHovered();
                }

                const bool isSelected{ canSelect && mState->mSelectedEntityID == value.mActorID };
                ImGui::TablePushBackgroundChannel();
                ImGui::GetWindowDrawList()->AddRectFilled( cardMinimum, cardMaximum, ImGui::GetColorU32( isSelected ? ImGuiCol_Header : isHovered ? ImGuiCol_HeaderHovered : ImGuiCol_TableRowBgAlt ), ImGui::GetStyle().FrameRounding );
                ImGui::TablePopBackgroundChannel();

                if ( hasActors ) {
                    if ( isFirst ) {
                        ImGui::SetCursorPosY( rowTop + textTop );
                        imgui::widget::FittedText( ( value.mActorID == 0 ? MKT_LOC( "git_scene_itself" ) : value.mActor ).c_str() );
                    }

                    ImGui::TableNextColumn();
                }

                ImGui::SetCursorPosY( rowTop + textTop );
                const imgui::ImGuiScopedColor quiet{ ImGuiCol_Text, imgui::widget::GetQuietTextColor() };
                imgui::widget::FittedText( value.mName.c_str() );
                ImGui::TableNextColumn();
                ImGui::SetCursorPosY( rowTop + textTop );

                // New, gone, or what it was and is.
                if ( value.mState != GitFileState::eChanged ) {
                    const auto look{ GetStateLook( value.mState ) };
                    ImGui::TextColored( imgui::GetColor( look.second ), "%s", MKT_LOC( look.first ).c_str() );
                }
                else {
                    if ( !value.mBefore.empty() ) {
                        ImGui::TextColored( imgui::GetColor( ThemeColor::eError ), "%s", value.mBefore.c_str() );
                        ImGui::SameLine();
                        ImGui::TextUnformatted( ICON_MD_ARROW_RIGHT_ALT );
                        ImGui::SameLine();
                    }

                    const auto end{ ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x };
                    const auto after{ value.mAfter.empty() ? eastl::string{ "-" } : value.mAfter };
                    ImGui::TextColored( imgui::GetColor( ThemeColor::eSuccess ), "%s", after.c_str() );

                    // What doesn't fit can be read here.
                    if ( ImGui::GetItemRectMax().x > end && ImGui::IsMouseHoveringRect( { table->Columns[ImGui::TableGetColumnIndex()].WorkMinX, cardMinimum.y }, cardMaximum ) ) {
                        ImGui::SetTooltip( "%s", string::Format( "{}\n{}", value.mBefore, after ).c_str() );
                    }
                }

                ImGui::PopID();
            }
        }

        ImGui::EndTable();
    }

    auto GitPanel::DrawLines( const GitFileChange &change ) -> void {
        const auto code{ imgui::ImGuiService::Get()->PushCodeFont() };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 0.0f, 2.0f } };
        const auto digit{ ImGui::CalcTextSize( "0" ).x };
        const auto numbers{ digit * 6.0f };
        const auto height{ ImGui::GetTextLineHeightWithSpacing() };
        const auto quiet{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto left{ ImGui::GetWindowPos().x };
        const auto right{ left + ImGui::GetWindowWidth() };
        ImGuiListClipper clipper{};
        clipper.Begin( as<int>( change.mLines.size() ), height );

        while ( clipper.Step() ) {
            for ( auto index{ clipper.DisplayStart }; index < clipper.DisplayEnd; ++index ) {
                const auto &line{ change.mLines[as<usize>( index )] };
                const auto corner{ ImGui::GetCursorScreenPos() };

                // Between two parts of the file.
                if ( line.mNumber == 0 ) {
                    draw->AddLine( { left, corner.y + height * 0.5f }, { right, corner.y + height * 0.5f }, ImGui::GetColorU32( ImGuiCol_Border ) );
                    ImGui::NewLine();
                    continue;
                }

                const bool isNew{ line.mSign == '+' };
                const auto color{ isNew ? ThemeColor::eSuccess : ThemeColor::eError };

                if ( line.mSign != ' ' ) {
                    draw->AddRectFilled( { left, corner.y }, { right, corner.y + height }, imgui::GetColorU32( color, kLineOpacity ) );
                }

                const auto number{ string::Format( "{:>5}", line.mNumber ) };
                const eastl::array<char, 2> sign{ line.mSign, '\0' };
                draw->AddText( { corner.x, corner.y + 1.0f }, quiet, number.c_str() );
                draw->AddText( { corner.x + numbers, corner.y + 1.0f }, line.mSign == ' ' ? quiet : imgui::GetColorU32( color ), sign.data() );
                ImGui::SetCursorPosX( ImGui::GetCursorPosX() + numbers + digit * 2.0f );
                ImGui::TextUnformatted( line.mText.c_str(), line.mText.c_str() + line.mText.size() );
            }
        }
    }

    auto GitPanel::DrawPictures( const GitFileChange &change ) -> void {
        if ( mPicturesRevision != change.mRevision ) {
            mPicturesRevision = change.mRevision;
            mBefore = LoadPreviewTexture( mDevice, filesystem::Path{ change.mBefore.mFile }, "GitPanel_Before" );
            mAfter = LoadPreviewTexture( mDevice, filesystem::Path{ change.mAfter.mFile }, "GitPanel_After" );
        }

        const auto draw{ []( const renderer::rhi::TextureHandle &texture, const GitPicture &picture, const cstr key, const f32 width ) -> void {
            ImGui::BeginGroup();

            if ( texture ) {
                const auto textHeight{ ImGui::GetTextLineHeightWithSpacing() * 2.0f };
                const ImVec2 room{ width, glm::max( width * 0.25f, ImGui::GetContentRegionAvail().y - textHeight ) };
                const ImVec2 real{ as<f32>( texture->GetWidth() ), as<f32>( texture->GetHeight() ) };
                const auto scale{ glm::min( glm::min( room.x / real.x, room.y / real.y ), 4.0f ) };
                imgui::widget::Image( texture, { real.x * scale, real.y * scale } );
                ImGui::TextDisabled( "%s", string::Format( "{}: {} x {}, {}", MKT_LOC( key ), texture->GetWidth(), texture->GetHeight(), FormatMemory( picture.mBytes ) ).c_str() );
            }
            else {
                ImGui::PushTextWrapPos( ImGui::GetCursorPosX() + width );
                ImGui::TextDisabled( "%s", string::Format( "{}: {}, {}", MKT_LOC( key ), FormatMemory( picture.mBytes ), MKT_LOC( "git_no_picture" ) ).c_str() );
                ImGui::PopTextWrapPos();
            }

            ImGui::EndGroup();
        } };

        if ( change.mBefore.mFile.empty() ) {
            draw( mAfter, change.mAfter, "git_state_new", ImGui::GetContentRegionAvail().x );
            return;
        }

        const auto width{ GetHalfWidth() };
        const auto start{ ImGui::GetCursorPosX() };
        draw( mBefore, change.mBefore, "git_before", width );
        ImGui::SameLine( start + width + ImGui::GetStyle().ItemSpacing.x );
        draw( mAfter, change.mAfter, "git_now", width );
    }

    auto GitPanel::DrawNote( const GitFileChange &change ) -> void {
        const auto key{ [&change]() -> cstr {
            switch ( change.mNote ) {
                case GitChangeNote::eNew:
                    return "git_note_new";
                case GitChangeNote::eDeleted:
                    return "git_note_deleted";
                case GitChangeNote::eTooLarge:
                    return "git_note_large";
                case GitChangeNote::eSame:
                    return "git_note_same";
                default:
                    return "git_note_changed";
            }
        }() };

        ImGui::TextWrapped( "%s", string::Format( fmt::runtime( MKT_LOC( key ).c_str() ), FormatMemory( change.mBytes ).c_str() ).c_str() );
    }

    auto GitPanel::DrawConflict( const GitFile &file ) -> void {
        ImGui::TextWrapped( "%s", MKT_LOC( "git_conflict_text" ).c_str() );
        ImGui::Spacing();
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetFieldPadding() };
        ImGui::BeginDisabled( !CanChangeFiles() );
        const ImVec2 size{ GetHalfWidth(), 0.0f };

        if ( ImGui::Button( MKT_LOC( "git_keep_mine" ).c_str(), size ) ) {
            mGit->Solve( file.mPath, GitSide::eMine );
        }

        ExplainObstacle( *mState );
        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "git_take_theirs" ).c_str(), size ) ) {
            mGit->Solve( file.mPath, GitSide::eTheirs );
        }

        ExplainObstacle( *mState );
        ImGui::Spacing();
        ImGui::TextWrapped( "%s", MKT_LOC( "git_conflict_by_hand" ).c_str() );

        if ( ImGui::Button( MKT_LOC( "git_solved" ).c_str(), size ) ) {
            mGit->Solve( file.mPath, eastl::nullopt );
        }

        ImGui::EndDisabled();
    }

    // =================================================
    // The small window
    // =================================================
    auto GitPanel::Ask( const Question question, const eastl::string &subject ) -> void {
        mQuestion = question;
        mSubject = subject;
        mAnswer.clear();
    }

    auto GitPanel::Accept() -> void {
        switch ( mQuestion ) {
            case Question::eUndo:
                for ( const auto &file: mGit->GetStatus().mFiles ) {
                    if ( file.mPath == mSubject ) {
                        mGit->UndoChanges( { file } );
                    }
                }

                break;
            case Question::eBranch:
                mGit->CreateBranch( mAnswer, mSubject );
                break;
            case Question::eServer:
                mGit->Connect( mAnswer );
                break;
            default:
                break;
        }
    }

    auto GitPanel::DrawQuestion() -> void {
        if ( mQuestion == Question::eNone ) {
            return;
        }

        const bool isUndo{ mQuestion == Question::eUndo };
        const bool isBranch{ mQuestion == Question::eBranch };
        const auto title{ isUndo ? string::Format( fmt::runtime( MKT_LOC( "git_undo_title" ).c_str() ), SplitPath( mSubject ).second.c_str() ) : MKT_LOC( isBranch ? "git_new_branch_title" : "git_connect_title" ) };
        const auto name{ title + kQuestionWindow };
        const bool isNew{ !ImGui::IsPopupOpen( name.c_str() ) };

        if ( isNew ) {
            ImGui::OpenPopup( name.c_str() );
        }

        const PopupStyle style{};
        ImGui::SetNextWindowSize( { kQuestionWidth * ImGui::GetFontSize(), 0.0f } );
        ImGui::SetNextWindowPos( ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        bool isOpen{ true };

        if ( imgui::widget::BeginDialog( name.c_str(), &isOpen, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            bool isAccepted{};
            ImGui::TextWrapped( "%s", MKT_LOC( isUndo ? "git_undo_text" : isBranch ? "git_new_branch_text" : "git_connect_text" ).c_str() );
            ImGui::Spacing();

            if ( !isUndo ) {
                if ( isNew ) {
                    ImGui::SetKeyboardFocusHere();
                }

                isAccepted = DrawTextField( "##Answer", isBranch ? "git_new_branch_hint" : "git_connect_hint", mAnswer, ImGuiInputTextFlags_EnterReturnsTrue ) && !mAnswer.empty();
                ImGui::Spacing();
            }

            const ImVec2 size{ GetHalfWidth(), 0.0f };
            ImGui::BeginDisabled( !isUndo && mAnswer.empty() );
            isAccepted |= ImGui::Button( MKT_LOC( isUndo ? "git_undo_accept" : isBranch ? "git_new_branch_accept" : "git_connect_accept" ).c_str(), size );
            ImGui::EndDisabled();
            ImGui::SameLine();

            if ( ImGui::Button( MKT_LOC( "editor_layer_cancel" ).c_str(), size ) || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
                isOpen = false;
            }

            if ( isAccepted ) {
                Accept();
                isOpen = false;
            }

            if ( !isOpen ) {
                ImGui::CloseCurrentPopup();
            }

            imgui::widget::EndDialog();
        }

        if ( !isOpen ) {
            mQuestion = Question::eNone;
        }
    }

    auto GitPanel::Commit( const bool isPushed ) -> void {
        eastl::vector<eastl::string> paths{};

        for ( const auto &file: mGit->GetStatus().mFiles ) {
            if ( mUnticked.find( file.mPath ) == mUnticked.end() ) {
                paths.push_back( file.mPath );
            }
        }

        mIsCommitting = true;
        mCommitStart = mGit->GetCommandCount();
        mGit->Commit( eastl::move( paths ), mMessage, isPushed );
    }

    auto GitPanel::OpenFile( const GitFile &file ) const -> void {
        const auto path{ GetDiskPath( mGit->GetStatus(), file.mPath ) };

        if ( filesystem::InferFileTypeFromPath( path ) == filesystem::FileType::eMikoto_Scene && mState->mCommands.mOpenScene ) {
            mState->mCommands.mOpenScene( path );
        }
        else if ( const auto *change{ mGit->GetChange( { .mFile = file, .mBefore = "HEAD" } ) }; file.mState == GitFileState::eConflict || ( change && change->mKind == GitChangeKind::eLines ) ) {
            ( void )filesystem::OpenInTextEditor( path, mState->mExternalEditor );
        }
        else {
            filesystem::OpenInExplorer( path );
        }
    }

}// namespace mikoto::editor
