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

#include <EASTL/utility.h>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Text/LocalizationService.hh>

#include <Theme/PopupStyle.hh>

#include <Application/EditorState.hh>
#include <Application/GitRepository.hh>
#include <Application/GitWidgets.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr cstr kMenu{ "##GitMenu" };

    // In font sizes.
    static constexpr f32 kLongestBranch{ 12.0f };
    static constexpr f32 kMenuInset{ 0.4f };
    static constexpr f32 kMenuWidth{ 16.0f };

    auto GetGitObstacle( const EditorState &state ) -> cstr {
        return state.mRuntimeActive ? "git_wait_play" : state.mHasUnsavedChanges ? "git_wait_save" : nullptr;
    }

    auto GetGitLabel( const cstr key, const u64 count ) -> eastl::string {
        return count == 0 ? MKT_LOC( key ) : string::Format( "{} {}", MKT_LOC( key ), count );
    }

    auto DrawGitTick( const cstr id, const cstr key, bool &isTicked, const bool isStrong ) -> bool {
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetTickPadding() };
        const auto &text{ MKT_LOC( key ) };
        bool isChanged{ imgui::widget::CheckBox( id, isTicked ) };
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();

        if ( isStrong ) {
            imgui::widget::StrongText( text.c_str() );
        }
        else {
            ImGui::TextUnformatted( text.c_str() );
        }

        if ( ImGui::IsItemClicked() ) {
            isTicked = !isTicked;
            isChanged = true;
        }

        return isChanged;
    }

    auto GetGitTickInset() -> f32 {
        return ImGui::GetFontSize() + imgui::widget::GetTickPadding().y * 2.0f + ImGui::GetStyle().ItemSpacing.x;
    }

    auto DrawGitMissing( GitRepository &git ) -> void {
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eWarning ) );
        ImGui::TextWrapped( "%s", MKT_LOC( "git_missing" ).c_str() );
        ImGui::PopStyleColor();

        const auto &get{ MKT_LOC( "git_get" ) };
        const auto &check{ MKT_LOC( "git_check_again" ) };
        const auto &style{ ImGui::GetStyle() };
        const auto width{ ImGui::CalcTextSize( get.c_str() ).x + ImGui::CalcTextSize( check.c_str() ).x + style.FramePadding.x * 4.0f + style.ItemSpacing.x * 2.0f };

        // Beside the sentence where there is room, else below it.
        ImGui::SameLine();

        if ( ImGui::GetContentRegionAvail().x < width ) {
            ImGui::NewLine();
        }

        if ( ImGui::Button( get.c_str() ) ) {
            filesystem::OpenInBrowser( kGitDownloadPage );
        }

        ImGui::SameLine();

        if ( ImGui::Button( check.c_str() ) ) {
            git.Refresh();
        }
    }

    auto DrawGitCreation( GitRepository &git, GitCreation &creation ) -> void {
        const auto *installation{ git.GetInstallation() };
        const bool hasLargeFiles{ installation && installation->mHasLargeFiles };

        // Without Git LFS the tick is off, but it comes back as it was once there is one.
        bool isOff{};
        ImGui::BeginDisabled( !hasLargeFiles );
        ( void )DrawGitTick( "##LargeFiles", "git_large_files", hasLargeFiles || !installation ? creation.mKeepsLargeFiles : isOff );
        ImGui::EndDisabled();

        if ( installation && installation->mHasGit && !hasLargeFiles ) {
            ImGui::SameLine();
            ImGui::TextDisabled( "%s", MKT_LOC( "git_large_files_missing" ).c_str() );
        }

        ( void )DrawGitTick( "##FirstCommit", "git_first_commit", creation.mCommits );
    }

    // What the footer shows beside the icon.
    static auto GetFooterName( const GitStatus &status ) -> eastl::string {
        if ( status.mState != GitState::eReady ) {
            return {};
        }

        const auto &name{ status.ShowsOlderVersion() ? MKT_LOC( "git_older_version" ) : status.mBranch };
        const auto longest{ kLongestBranch * ImGui::GetFontSize() };

        if ( ImGui::CalcTextSize( name.c_str() ).x <= longest ) {
            return name;
        }

        const auto *end{ ImGui::GetFont()->CalcWordWrapPosition( ImGui::GetFontSize(), name.c_str(), name.c_str() + name.size(), longest ) };
        return eastl::string{ name.c_str(), end } + "...";
    }

    static auto GetFooterCount( const GitStatus &status ) -> eastl::string {
        return status.mState == GitState::eReady && !status.mFiles.empty() ? string::Format( "{}", status.mFiles.size() ) : eastl::string{};
    }

    auto GetGitFooterWidth( const GitRepository &git ) -> f32 {
        const auto &status{ git.GetStatus() };

        if ( status.mState == GitState::eNoProject ) {
            return 0.0f;
        }

        const auto gap{ ImGui::GetStyle().ItemInnerSpacing.x };
        auto width{ ImGui::CalcTextSize( ICON_MDI_SOURCE_BRANCH ).x };

        for ( const auto &text: { GetFooterName( status ), GetFooterCount( status ) } ) {
            width += text.empty() ? 0.0f : gap + ImGui::CalcTextSize( text.c_str() ).x;
        }

        return width;
    }

    static auto DrawMenu( GitRepository &git, const EditorState &state ) -> bool {
        const auto &status{ git.GetStatus() };
        const auto *obstacle{ GetGitObstacle( state ) };
        bool opensPanel{};

        if ( status.mState == GitState::eNotInstalled ) {
            DrawGitMissing( git );
            return false;
        }

        if ( status.mState == GitState::eReady ) {
            ImGui::PushTextWrapPos( ImGui::GetCursorPosX() + kMenuWidth * ImGui::GetFontSize() );
            ImGui::TextDisabled( "%s", status.mFiles.empty() ? MKT_LOC( "git_no_changes" ).c_str()
                                                             : string::Format( fmt::runtime( MKT_LOC( "git_changed_files" ).c_str() ), status.mFiles.size() ).c_str() );
            ImGui::PopTextWrapPos();
            ImGui::Spacing();

            opensPanel |= imgui::widget::MenuItem( MKT_LOC( "git_commit_menu" ).c_str(), nullptr, false, !status.mFiles.empty() );

            if ( !status.mRemotes.empty() && !status.mBranch.empty() ) {
                if ( imgui::widget::MenuItem( GetGitLabel( "git_pull", status.mToPull ).c_str(), nullptr, false, !git.IsBusy() && !obstacle ) ) {
                    git.Pull();
                }

                if ( obstacle ) {
                    imgui::widget::TooltipText( MKT_LOC( obstacle ) );
                }

                if ( imgui::widget::MenuItem( GetGitLabel( "git_push", status.mToPush ).c_str(), nullptr, false, !git.IsBusy() ) ) {
                    git.Push();
                }
            }

            ImGui::Separator();
        }
        else {
            ImGui::TextDisabled( "%s", MKT_LOC( status.mState == GitState::eNoRepository ? "git_no_repository" : status.mState == GitState::eReading ? "git_reading" : "git_unreadable" ).c_str() );
            ImGui::Spacing();
        }

        opensPanel |= imgui::widget::MenuItem( MKT_LOC( "git_open_panel" ).c_str() );
        return opensPanel;
    }

    auto DrawGitFooter( GitRepository &git, const EditorState &state ) -> bool {
        const auto &status{ git.GetStatus() };

        if ( status.mState == GitState::eNoProject ) {
            return false;
        }

        const auto position{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ GetGitFooterWidth( git ), ImGui::GetTextLineHeight() };
        const bool isPressed{ ImGui::InvisibleButton( "##Git", size ) };
        const bool isBright{ status.mState == GitState::eReady || ImGui::IsItemHovered() || ImGui::IsPopupOpen( kMenu ) };
        imgui::SetCursorHandOnLastItemHovered();
        imgui::widget::TooltipText( MKT_LOC( status.mState == GitState::eNotInstalled ? "git_missing" : status.mState == GitState::eNoRepository ? "git_no_repository" : "git_title" ) );

        auto *draw{ ImGui::GetWindowDrawList() };
        const auto gap{ ImGui::GetStyle().ItemInnerSpacing.x };
        auto x{ position.x };

        const auto addText{ [&]( const cstr text, const ImU32 color ) -> void {
            draw->AddText( { x, position.y }, color, text );
            x += ImGui::CalcTextSize( text ).x + gap;
        } };

        const auto ink{ ImGui::GetColorU32( isBright ? ImGuiCol_Text : ImGuiCol_TextDisabled ) };
        addText( ICON_MDI_SOURCE_BRANCH, status.mState == GitState::eNotInstalled ? imgui::GetColorU32( imgui::ThemeColor::eWarning ) : ink );

        if ( const auto name{ GetFooterName( status ) }; !name.empty() ) {
            addText( name.c_str(), ink );
        }

        if ( const auto count{ GetFooterCount( status ) }; !count.empty() ) {
            addText( count.c_str(), imgui::GetColorU32( status.HasConflicts() ? imgui::ThemeColor::eWarning : imgui::ThemeColor::eAccent ) );
        }

        if ( isPressed ) {
            ImGui::OpenPopup( kMenu );
        }

        ImGui::SetNextWindowPos( { position.x + size.x, position.y - ImGui::GetFontSize() * kMenuInset }, ImGuiCond_Always, { 1.0f, 1.0f } );
        ImGui::SetNextWindowSizeConstraints( { kMenuWidth * ImGui::GetFontSize(), 0.0f }, { FLT_MAX, FLT_MAX } );
        const PopupStyle style{};
        bool opensPanel{};

        if ( ImGui::BeginPopup( kMenu, ImGuiWindowFlags_NoMove ) ) {
            opensPanel = DrawMenu( git, state );

            if ( opensPanel ) {
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }

        return opensPanel;
    }

}// namespace mikoto::editor
