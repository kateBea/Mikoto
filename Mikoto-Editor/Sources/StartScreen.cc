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

#include <filesystem>
#include <system_error>

#include <SDL3/SDL_time.h>

#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <Application/PreviewImage.hh>
#include <Application/StartScreen.hh>
#include <Core/CVar.hh>
#include <Core/String.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    static constexpr ImVec2 kPreferredSize{ 1080.0f, 660.0f };
    static constexpr core::f32 kWorkspaceMargin{ 32.0f };
    // The share of the width the recent projects take; the buttons have the rest.
    static constexpr core::f32 kProjectsShare{ 0.64f };
    static constexpr core::f32 kPreviewAspectRatio{ 16.0f / 9.0f };
    // The welcome art leaves at least this share of the height to the welcome text.
    static constexpr core::f32 kWelcomeMaxHeightShare{ 0.75f };
    static constexpr core::f32 kPreviewRounding{ 6.0f };
    static constexpr core::f32 kButtonHeight{ 36.0f };
    // The share of the left side's width the chosen project's preview takes; its details have the rest.
    static constexpr core::f32 kPreviewWidthShare{ 0.56f };
    // The project's name over its details.
    static constexpr core::f32 kTitleScale{ 1.5f };
    static constexpr core::f32 kSectionSpacing{ 10.0f };
    static constexpr core::f32 kLineSpacing{ 4.0f };
    // Recent list rows.
    static constexpr core::f32 kRowPadding{ 6.0f };
    static constexpr core::f32 kRowRounding{ 4.0f };
    static constexpr core::f32 kThumbnailRounding{ 3.0f };
    // The splash art's size ( Splash.png, 1440 x 920 ).
    static constexpr core::f32 kWelcomeAspectRatio{ 1440.0f / 920.0f };

    // The splash art, registered by the editor from its configuration.
    static constexpr const char *kSplashVariable{ "editor.splash" };

    // A time from the list, in the user's time zone: "2026-12-15 18:40", or empty for none.
    static auto FormatTime( core::i64 time ) -> eastl::string {
        SDL_DateTime date{};

        if ( time == 0 || !SDL_TimeToDateTime( static_cast<SDL_Time>( time ), &date, true ) ) {
            return {};
        }

        return string::Format( "{:04}-{:02}-{:02} {:02}:{:02}", date.year, date.month, date.day, date.hour, date.minute );
    }

    static auto Exists( const filesystem::Path &path ) -> bool {
        std::error_code error{};
        return std::filesystem::is_regular_file( path.GetPathTyped<std::filesystem::path>(), error );
    }

    auto StartScreen::Open() -> void {
        Reload();
        mVisible = true;
    }

    auto StartScreen::Close() -> void {
        mVisible = false;
    }

    auto StartScreen::IsOpen() const -> bool {
        return mVisible;
    }

    auto StartScreen::GetChosenProject() const -> const filesystem::Path & {
        return mChosen;
    }

    auto StartScreen::GetRecentProjects() -> RecentProjects & {
        return mRecent;
    }

    auto StartScreen::Reload() -> void {
        mRecent = RecentProjects::Load();
        mSelected = 0;

        for ( auto &[path, preview]: mPreviews ) {
            mRetired.push_back( eastl::move( preview ) );
        }

        mPreviews.clear();
    }

    auto StartScreen::GetPreview( renderer::rhi::IGpuDevice *device, const filesystem::Path &projectFile ) -> const renderer::rhi::TextureHandle & {
        const eastl::string key{ projectFile.GetC_Str() };

        if ( const auto found{ mPreviews.find( key ) }; found != mPreviews.end() ) {
            return found->second;
        }

        return mPreviews[key] = LoadPreviewTexture( device, RecentProjects::FindPreview( projectFile ), "Start screen preview" );
    }

    auto StartScreen::Draw( renderer::rhi::IGpuDevice *device, ImVec2 workspacePosition, ImVec2 workspaceSize,
        bool hasWorkspace ) -> StartScreenAction {
        MKT_BEGIN_PROFILER();

        // Textures replaced during the last frame have been drawn for the last time.
        mRetired.clear();

        if ( !mVisible && hasWorkspace ) {
            return StartScreenAction::eNone;
        }

        const ImVec2 size{
            eastl::min( kPreferredSize.x, eastl::max( 1.0f, workspaceSize.x - kWorkspaceMargin ) ),
            eastl::min( kPreferredSize.y, eastl::max( 1.0f, workspaceSize.y - kWorkspaceMargin ) )
        };
        const ImVec2 center{ workspacePosition.x + workspaceSize.x * 0.5f, workspacePosition.y + workspaceSize.y * 0.5f };

        ImGui::SetNextWindowViewport( ImGui::GetMainViewport()->ID );
        ImGui::SetNextWindowPos( center, ImGuiCond_Always, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSize( size, ImGuiCond_Always );

        constexpr ImGuiWindowFlags flags{
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse
        };

        // Without a workspace there is nothing to go back to, so it cannot be closed.
        bool open{ true };
        const auto title{ MKT_LOC( "start_screen_title" ) + "###StartScreen" };

        if ( !imgui::BeginWindow( title.c_str(), hasWorkspace ? &open : nullptr, flags ) || !open ) {
            ImGui::End();
            mVisible = mVisible && open;
            return StartScreenAction::eNone;
        }

        auto action{ StartScreenAction::eNone };
        const auto &style{ ImGui::GetStyle() };
        const core::f32 available{ eastl::max( 1.0f, ImGui::GetContentRegionAvail().x - style.ItemSpacing.x ) };

        if ( ImGui::BeginChild( "##StartProjects", { available * kProjectsShare, 0.0f } ) ) {
            const auto projects{ mRecent.GetProjects() };

            if ( projects.empty() ) {
                DrawWelcome( device );
            }
            else {
                mSelected = eastl::min( mSelected, projects.size() - 1 );
                DrawProject( device, projects[mSelected] );
                DrawList( device, action );
            }
        }

        ImGui::EndChild();
        ImGui::SameLine();

        if ( ImGui::BeginChild( "##StartActions", { 0.0f, 0.0f } ) ) {
            DrawButtons( hasWorkspace, action );
        }

        ImGui::EndChild();

        const bool closeWithEscape{ hasWorkspace && ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows ) &&
            !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed( ImGuiKey_Escape ) };

        if ( action != StartScreenAction::eNone || closeWithEscape ) {
            Close();
        }

        ImGui::End();
        return action;
    }

    auto StartScreen::DrawProject( renderer::rhi::IGpuDevice *device, const RecentProject &project ) -> void {
        // The preview on the left and the details beside it, so the recent list below keeps its room;
        // its Open and Remove buttons are on the right, under the start buttons.
        const core::f32 width{ ImGui::GetContentRegionAvail().x };
        const core::f32 previewWidth{ width * kPreviewWidthShare };
        const core::f32 previewHeight{ previewWidth / kPreviewAspectRatio };
        const ImVec2 min{ ImGui::GetCursorScreenPos() };
        const ImVec2 max{ min.x + previewWidth, min.y + previewHeight };
        const auto &preview{ GetPreview( device, project.mPath ) };
        auto *drawList{ ImGui::GetWindowDrawList() };

        DrawPreviewImage( drawList, min, max, preview, kPreviewRounding );

        // Without a capture yet, say when one comes.
        if ( !preview ) {
            const auto &hint{ MKT_LOC( "start_screen_no_preview" ) };
            const core::f32 wrap{ previewWidth - kRowPadding * 4.0f };
            const ImVec2 hintSize{ ImGui::CalcTextSize( hint.c_str(), nullptr, false, wrap ) };
            drawList->AddText( ImGui::GetFont(), ImGui::GetFontSize(),
                { ( min.x + max.x - hintSize.x ) * 0.5f, ( min.y + max.y ) * 0.5f + ImGui::GetTextLineHeightWithSpacing() },
                ImGui::GetColorU32( ImGuiCol_TextDisabled ), hint.c_str(), nullptr, wrap );
        }

        ImGui::Dummy( { previewWidth, previewHeight } );
        ImGui::SameLine( 0.0f, kSectionSpacing * 2.0f );

        const bool exists{ Exists( project.mPath ) };
        const auto folder{ project.mPath.GetPathTyped<std::filesystem::path>().parent_path() };
        const auto opened{ FormatTime( project.mOpenedAt ) };
        const auto saved{ FormatTime( project.mSavedAt ) };
        const core::f32 detailsWidth{ eastl::max( 1.0f, ImGui::GetContentRegionAvail().x ) };

        ImGui::BeginGroup();
        ImGui::PushTextWrapPos( ImGui::GetCursorPosX() + detailsWidth );

        {
            const imgui::ImGuiScopedTextFont title{ ImGui::GetFont(), ImGui::GetFontSize() * kTitleScale };
            ImGui::TextUnformatted( project.mName.c_str() );
        }

        ImGui::TextDisabled( "%s", reinterpret_cast<const char *>( folder.u8string().c_str() ) );
        ImGui::Dummy( { 0.0f, kSectionSpacing } );

        ImGui::TextDisabled( "%s", MKT_LOC( "start_screen_last_opened" ).c_str() );
        ImGui::TextUnformatted( opened.empty() ? "-" : opened.c_str() );
        ImGui::Dummy( { 0.0f, kLineSpacing } );
        ImGui::TextDisabled( "%s", MKT_LOC( "start_screen_last_saved" ).c_str() );
        ImGui::TextUnformatted( saved.empty() ? MKT_LOC( "start_screen_not_saved" ).c_str() : saved.c_str() );

        if ( !exists ) {
            ImGui::Dummy( { 0.0f, kLineSpacing } );
            ImGui::TextColored( ImGui::GetStyle().Colors[ImGuiCol_PlotHistogram], "%s", MKT_LOC( "start_screen_missing" ).c_str() );
        }

        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        ImGui::Dummy( { 0.0f, kSectionSpacing } );
    }

    auto StartScreen::DrawList( renderer::rhi::IGpuDevice *device, StartScreenAction &action ) -> void {
        ImGui::SeparatorText( MKT_LOC( "start_screen_recent" ).c_str() );

        if ( !ImGui::BeginChild( "##StartRecent", { 0.0f, 0.0f } ) ) {
            ImGui::EndChild();
            return;
        }

        const auto &style{ ImGui::GetStyle() };
        const auto projects{ mRecent.GetProjects() };
        // Two lines of text ( name and folder ) with padding; the thumbnail fills the row's height.
        const core::f32 rowHeight{ ImGui::GetTextLineHeight() * 2.0f + style.ItemSpacing.y + kRowPadding * 2.0f };
        const core::f32 thumbnailHeight{ rowHeight - kRowPadding * 2.0f };
        const ImVec2 thumbnailSize{ thumbnailHeight * kPreviewAspectRatio, thumbnailHeight };
        auto *drawList{ ImGui::GetWindowDrawList() };
        filesystem::Path removed{};

        for ( core::usize index{}; index < projects.size(); ++index ) {
            const auto &project{ projects[index] };
            const bool exists{ Exists( project.mPath ) };
            const auto folder{ project.mPath.GetPathTyped<std::filesystem::path>().parent_path() };
            const auto opened{ FormatTime( project.mOpenedAt ) };

            ImGui::PushID( static_cast<int>( index ) );

            const ImVec2 min{ ImGui::GetCursorScreenPos() };
            const ImVec2 max{ min.x + ImGui::GetContentRegionAvail().x, min.y + rowHeight };
            ImGui::InvisibleButton( "##Row", { max.x - min.x, rowHeight } );

            const bool hovered{ ImGui::IsItemHovered() };

            if ( ImGui::IsItemClicked( ImGuiMouseButton_Left ) || ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
                mSelected = index;
            }

            if ( exists && hovered && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
                mChosen = project.mPath;
                action = StartScreenAction::eOpenRecentProject;
            }

            imgui::widget::ItemTooltip( "%s", project.mPath.GetC_Str() );

            if ( ImGui::BeginPopupContextItem() ) {
                ImGui::BeginDisabled( !exists );

                if ( ImGui::MenuItem( MKT_LOC( "start_screen_open" ).c_str() ) ) {
                    mChosen = project.mPath;
                    action = StartScreenAction::eOpenRecentProject;
                }

                if ( ImGui::MenuItem( MKT_LOC( "start_screen_show_in_explorer" ).c_str() ) ) {
                    filesystem::OpenInExplorer( filesystem::Path{ folder } );
                }

                ImGui::EndDisabled();

                if ( ImGui::MenuItem( MKT_LOC( "start_screen_remove" ).c_str() ) ) {
                    removed = project.mPath;
                }

                ImGui::EndPopup();
            }

            // The row: a rounded highlight only when hovered or chosen, the thumbnail, the name over
            // its folder, and when it was opened on the right. A missing project is dimmed.
            if ( index == mSelected || hovered ) {
                drawList->AddRectFilled( min, max, ImGui::GetColorU32( index == mSelected ? ImGuiCol_HeaderActive : ImGuiCol_HeaderHovered ), kRowRounding );
            }

            const ImVec2 thumbnailMin{ min.x + kRowPadding, min.y + kRowPadding };
            DrawPreviewImage( drawList, thumbnailMin, { thumbnailMin.x + thumbnailSize.x, thumbnailMin.y + thumbnailSize.y }, GetPreview( device, project.mPath ), kThumbnailRounding );

            const ImU32 text{ ImGui::GetColorU32( exists ? ImGuiCol_Text : ImGuiCol_TextDisabled ) };
            const ImU32 muted{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
            const ImVec2 textPosition{ thumbnailMin.x + thumbnailSize.x + kRowPadding * 1.5f, thumbnailMin.y };
            const core::f32 dateWidth{ opened.empty() ? 0.0f : ImGui::CalcTextSize( opened.c_str() ).x };
            const ImVec4 clip{ textPosition.x, min.y, max.x - dateWidth - kRowPadding * 2.0f, max.y };
            const auto folderText{ folder.u8string() };

            drawList->AddText( ImGui::GetFont(), ImGui::GetFontSize(), textPosition, text, project.mName.c_str(), nullptr, 0.0f, &clip );
            drawList->AddText( ImGui::GetFont(), ImGui::GetFontSize(), { textPosition.x, textPosition.y + ImGui::GetTextLineHeight() + style.ItemSpacing.y },
                muted, reinterpret_cast<const char *>( folderText.c_str() ), nullptr, 0.0f, &clip );

            if ( !opened.empty() ) {
                drawList->AddText( { max.x - dateWidth - kRowPadding, textPosition.y }, muted, opened.c_str() );
            }

            ImGui::PopID();
        }

        ImGui::EndChild();

        // After the loop: removing changes the list it walks.
        if ( !removed.IsEmpty() ) {
            mRecent.Remove( removed );
        }
    }

    auto StartScreen::DrawWelcome( renderer::rhi::IGpuDevice *device ) -> void {
        if ( !eastl::exchange( mWelcomeChecked, true ) ) {
            const auto image{ core::CVarRegistry::Get()->GetValue<eastl::string>( kSplashVariable, "" ) };
            mWelcomeImage = LoadPreviewTexture( device, filesystem::Path{ image }, "Start screen welcome" );
        }

        const core::f32 width{ ImGui::GetContentRegionAvail().x };
        const core::f32 height{ eastl::min( width / kWelcomeAspectRatio, ImGui::GetContentRegionAvail().y * kWelcomeMaxHeightShare ) };
        const ImVec2 min{ ImGui::GetCursorScreenPos() };

        DrawPreviewImage( ImGui::GetWindowDrawList(), min, { min.x + width, min.y + height }, mWelcomeImage, kPreviewRounding );
        ImGui::Dummy( { width, height } );
        ImGui::Spacing();
        ImGui::TextWrapped( "%s", MKT_LOC( "start_screen_welcome" ).c_str() );
    }

    auto StartScreen::DrawButtons( bool hasWorkspace, StartScreenAction &action ) -> void {
        ImGui::TextWrapped( "%s", MKT_LOC( "editor_layer_open_a_project_create_one_or_enter_sandbox_to_test" ).c_str() );
        ImGui::Spacing();

        const ImVec2 buttonSize{ eastl::max( 1.0f, ImGui::GetContentRegionAvail().x ), kButtonHeight };

        const auto button = [&buttonSize, &action]( const char *icon, const char *key, StartScreenAction choice, const char *tooltipKey = nullptr ) {
            const auto label{ string::Format( "{} {}", icon, MKT_LOC( key ).c_str() ) };

            if ( imgui::widget::AccentButton( label.c_str(), buttonSize ) ) {
                action = choice;
            }

            imgui::SetCursorHandOnLastItemHovered();

            if ( tooltipKey ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( tooltipKey ).c_str() );
            }
        };

        button( ICON_MD_ADD, "editor_layer_new_project", StartScreenAction::eNewProject );
        button( ICON_MD_FOLDER_OPEN, "editor_layer_open_project", StartScreenAction::eOpenProject );
        button( ICON_MD_VIEW_IN_AR, "scene_viewer_open", StartScreenAction::eOpenSceneFile, "scene_viewer_description" );
        button( ICON_MD_APPS, "world_selector_button", StartScreenAction::eDemoProjects );

        // The Sandbox replaces nothing, so it is offered only before a workspace is open.
        if ( !hasWorkspace ) {
            button( ICON_MD_SCIENCE, "editor_layer_sandbox", StartScreenAction::eSandbox, "editor_layer_sandbox_description" );
        }

        DrawProjectButtons( action );
    }

    auto StartScreen::DrawProjectButtons( StartScreenAction &action ) -> void {
        const auto projects{ mRecent.GetProjects() };

        if ( projects.empty() ) {
            return;
        }

        // The chosen recent project's own actions, set apart from the ones above.
        const auto &project{ projects[eastl::min( mSelected, projects.size() - 1 )] };
        const bool exists{ Exists( project.mPath ) };
        const core::f32 width{ eastl::max( 1.0f, ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f ) };

        ImGui::Dummy( { 0.0f, kSectionSpacing * 2.0f } );
        ImGui::BeginDisabled( !exists );

        if ( imgui::widget::AccentButton( string::Format( "{} {}", ICON_MD_FOLDER_OPEN, MKT_LOC( "start_screen_open" ).c_str() ).c_str(), { width, kButtonHeight } ) ) {
            mChosen = project.mPath;
            action = StartScreenAction::eOpenRecentProject;
        }

        imgui::SetCursorHandOnLastItemHovered();
        ImGui::EndDisabled();
        ImGui::SameLine();

        if ( imgui::widget::DangerButton( MKT_LOC( "start_screen_remove" ).c_str(), { width, kButtonHeight } ) ) {
            // A copy: removing frees the entry project refers to.
            const auto path{ project.mPath };
            mRecent.Remove( path );
        }

        imgui::SetCursorHandOnLastItemHovered();
    }
}// namespace mikoto::editor
