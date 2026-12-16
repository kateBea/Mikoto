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

    // The share of the width the recent projects' window takes; Start has the rest.
    static constexpr core::f32 kProjectsShare{ 0.64f };
    static constexpr core::f32 kWindowGap{ 12.0f };
    static constexpr core::f32 kPreviewAspectRatio{ 16.0f / 9.0f };
    
    // The welcome art leaves at least this share of the height to the welcome text.
    static constexpr core::f32 kWelcomeMaxHeightShare{ 0.75f };
    static constexpr core::f32 kPreviewRounding{ 6.0f };
    static constexpr core::f32 kButtonHeight{ 36.0f };
    
    // A row's Open and Remove buttons: a frame's height plus this, and at least this wide.
    static constexpr core::f32 kRowButtonPadding{ 4.0f };
    static constexpr core::f32 kRowButtonMinWidth{ 72.0f };
    
    // The share of the left side's width the chosen project's preview takes; its details have the rest.
    static constexpr core::f32 kPreviewWidthShare{ 0.56f };
    
    // The project's name over its details.
    static constexpr core::f32 kTitleScale{ 1.5f };
    static constexpr core::f32 kSectionSpacing{ 10.0f };
    static constexpr core::f32 kLineSpacing{ 4.0f };
    
    // Recent list rows.
    static constexpr core::f32 kRowPadding{ 6.0f };
    static constexpr core::f32 kRowRounding{ 4.0f };
    static constexpr core::f32 kSelectedRowAlpha{ 0.5f };
    static constexpr core::f32 kHoveredRowAlpha{ 0.3f };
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

    auto StartScreen::Draw( renderer::rhi::IGpuDevice *device, ImVec2 workspacePosition, ImVec2 workspaceSize, bool hasWorkspace ) -> StartScreenAction {
        MKT_BEGIN_PROFILER();

        // Textures replaced during the last frame have been drawn for the last time.
        mRetired.clear();

        if ( !mVisible && hasWorkspace ) {
            return StartScreenAction::eNone;
        }

        // Two windows side by side, centred together: the recent projects ( or the welcome ) on the
        // left and Start, with the ways into a workspace, on the right.
        const ImVec2 size{
            eastl::min( kPreferredSize.x, eastl::max( 1.0f, workspaceSize.x - kWorkspaceMargin ) ),
            eastl::min( kPreferredSize.y, eastl::max( 1.0f, workspaceSize.y - kWorkspaceMargin ) )
        };

        const ImVec2 origin{ workspacePosition.x + ( workspaceSize.x - size.x ) * 0.5f, workspacePosition.y + ( workspaceSize.y - size.y ) * 0.5f };
        const core::f32 projectsWidth{ eastl::max( 1.0f, ( size.x - kWindowGap ) * kProjectsShare ) };
        const core::f32 startWidth{ eastl::max( 1.0f, size.x - kWindowGap - projectsWidth ) };
        const auto projects{ mRecent.GetProjects() };

        auto action{ StartScreenAction::eNone };
        bool open{ true };
        bool focused{};

        const auto projectsTitle{ ( projects.empty() ? MKT_LOC( "editor_layer_welcome_to_mikoto" ) : MKT_LOC( "start_screen_recent" ) ) + "###StartRecent" };

        if ( BeginPanel( projectsTitle.c_str(), origin, { projectsWidth, size.y }, hasWorkspace ? &open : nullptr ) ) {
            if ( projects.empty() ) {
                DrawWelcome( device );
            }
            else {
                mSelected = eastl::min( mSelected, projects.size() - 1 );
                DrawProject( device, projects[mSelected] );
                DrawList( device, action );
            }
        }

        focused = focused || ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows );
        ImGui::End();

        const auto startTitle{ MKT_LOC( "start_screen_title" ) + "###StartScreen" };

        if ( BeginPanel( startTitle.c_str(), { origin.x + projectsWidth + kWindowGap, origin.y }, { startWidth, size.y }, hasWorkspace ? &open : nullptr ) ) {
            DrawButtons( hasWorkspace, action );
        }

        focused = focused || ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows );
        ImGui::End();

        // Without a workspace there is nothing to go back to, so neither window closes then.
        const bool closeWithEscape{ hasWorkspace && focused && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed( ImGuiKey_Escape ) };

        if ( action != StartScreenAction::eNone || closeWithEscape || !open ) {
            Close();
        }

        return action;
    }

    auto StartScreen::BeginPanel( const char *title, ImVec2 position, ImVec2 size, bool *open ) -> bool {
        constexpr ImGuiWindowFlags flags{
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse
        };

        ImGui::SetNextWindowViewport( ImGui::GetMainViewport()->ID );
        ImGui::SetNextWindowPos( position, ImGuiCond_Always );
        ImGui::SetNextWindowSize( size, ImGuiCond_Always );
        return imgui::BeginWindow( title, open, flags );
    }

    auto StartScreen::DrawProject( renderer::rhi::IGpuDevice *device, const RecentProject &project ) -> void {
        // The preview on the left and the details beside it, so the recent list below keeps its room;
        // its Open and Remove buttons are in its row of the list.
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
        // The window's title already names the list; a rule sets it apart from the chosen project.
        ImGui::Separator();
        ImGui::Dummy( { 0.0f, kLineSpacing } );

        if ( !ImGui::BeginChild( "##StartRecent", { 0.0f, 0.0f } ) ) {
            ImGui::EndChild();
            return;
        }

        const auto &style{ ImGui::GetStyle() };
        const auto projects{ mRecent.GetProjects() };
        const core::f32 line{ ImGui::GetTextLineHeight() };
        const core::f32 buttonHeight{ ImGui::GetFrameHeight() + kRowButtonPadding };

        // The left holds the name over the folder; the right the date over the Open and Remove
        // buttons. The row is as tall as the taller side, and the thumbnail fills its height.
        const core::f32 contentHeight{ eastl::max( line * 2.0f + style.ItemSpacing.y, line + style.ItemSpacing.y + buttonHeight ) };
        const core::f32 rowHeight{ contentHeight + kRowPadding * 2.0f };
        const ImVec2 thumbnailSize{ contentHeight * kPreviewAspectRatio, contentHeight };
        const auto openLabel{ string::Format( "{} {}", ICON_MD_FOLDER_OPEN, MKT_LOC( "start_screen_open" ).c_str() ) };
        const auto &removeLabel{ MKT_LOC( "start_screen_remove" ) };
        const ImVec2 openSize{ eastl::max( kRowButtonMinWidth, ImGui::CalcTextSize( openLabel.c_str() ).x + style.FramePadding.x * 4.0f ), buttonHeight };
        const ImVec2 removeSize{ eastl::max( kRowButtonMinWidth, ImGui::CalcTextSize( removeLabel.c_str() ).x + style.FramePadding.x * 4.0f ), buttonHeight };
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

            // The row's own buttons are drawn over it afterwards and take the mouse first.
            ImGui::SetNextItemAllowOverlap();
            ImGui::InvisibleButton( "##Row", { max.x - min.x, rowHeight } );

            const bool hovered{ ImGui::IsItemHovered() };
            // Still lit while the mouse is on the row's own buttons.
            const bool lit{ ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenOverlappedByItem ) };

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

                if ( ImGui::MenuItem( removeLabel.c_str() ) ) {
                    removed = project.mPath;
                }

                ImGui::EndPopup();
            }

            // A rounded highlight only when hovered or chosen, see-through so the row's buttons ( the
            // theme's button colour, which selection shares ) still stand out on it. A missing
            // project is dimmed.
            if ( index == mSelected ) {
                drawList->AddRectFilled( min, max, ImGui::GetColorU32( ImGuiCol_Header, kSelectedRowAlpha ), kRowRounding );
            }
            else if ( lit ) {
                drawList->AddRectFilled( min, max, ImGui::GetColorU32( ImGuiCol_HeaderHovered, kHoveredRowAlpha ), kRowRounding );
            }

            const ImVec2 thumbnailMin{ min.x + kRowPadding, min.y + kRowPadding };
            DrawPreviewImage( drawList, thumbnailMin, { thumbnailMin.x + thumbnailSize.x, thumbnailMin.y + thumbnailSize.y }, GetPreview( device, project.mPath ), kThumbnailRounding );

            // The right side: the date at the top, Remove and Open at the bottom right.
            const core::f32 buttonsTop{ max.y - kRowPadding - buttonHeight };
            const core::f32 openLeft{ max.x - kRowPadding - openSize.x };
            const core::f32 removeLeft{ openLeft - style.ItemSpacing.x - removeSize.x };
            const core::f32 dateWidth{ opened.empty() ? 0.0f : ImGui::CalcTextSize( opened.c_str() ).x };

            // The left side: the name and folder, cut before the date and the buttons.
            const ImU32 text{ ImGui::GetColorU32( exists ? ImGuiCol_Text : ImGuiCol_TextDisabled ) };
            const ImU32 muted{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
            const ImVec2 textPosition{ thumbnailMin.x + thumbnailSize.x + kRowPadding * 1.5f, thumbnailMin.y };
            const core::f32 textRight{ eastl::min( max.x - dateWidth, removeLeft ) - kRowPadding * 2.0f };
            const ImVec4 clip{ textPosition.x, min.y, textRight, max.y };
            const auto folderText{ folder.u8string() };

            drawList->AddText( ImGui::GetFont(), ImGui::GetFontSize(), textPosition, text, project.mName.c_str(), nullptr, 0.0f, &clip );
            drawList->AddText( ImGui::GetFont(), ImGui::GetFontSize(), { textPosition.x, textPosition.y + line + style.ItemSpacing.y },
                muted, reinterpret_cast<const char *>( folderText.c_str() ), nullptr, 0.0f, &clip );

            if ( !opened.empty() ) {
                drawList->AddText( { max.x - dateWidth - kRowPadding, textPosition.y }, muted, opened.c_str() );
            }

            ImGui::SetCursorScreenPos( { removeLeft, buttonsTop } );

            if ( imgui::widget::DangerButton( removeLabel.c_str(), removeSize ) ) {
                removed = project.mPath;
            }

            imgui::SetCursorHandOnLastItemHovered();
            ImGui::SetCursorScreenPos( { openLeft, buttonsTop } );
            ImGui::BeginDisabled( !exists );

            if ( imgui::widget::AccentButton( openLabel.c_str(), openSize ) ) {
                mChosen = project.mPath;
                action = StartScreenAction::eOpenRecentProject;
            }

            imgui::SetCursorHandOnLastItemHovered();
            ImGui::EndDisabled();

            // Back under the row; the empty item keeps the layout's spacing between rows.
            ImGui::SetCursorScreenPos( { min.x, max.y } );
            ImGui::Dummy( { 0.0f, 0.0f } );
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
    }
}// namespace mikoto::editor
