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
#include <EASTL/array.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Application/HomeScreen.hh>
#include <Application/MarkdownView.hh>
#include <Application/PreviewImage.hh>

#include <Core/CVar.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Text/LocalizationService.hh>

#include <Theme/PopupStyle.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kSideWidth{ 15.5f };
    static constexpr f32 kSidePadding{ 0.9f };
    static constexpr f32 kPagePaddingX{ 1.75f };
    static constexpr f32 kPagePaddingY{ 1.5f };
    static constexpr f32 kGap{ 0.875f };
    static constexpr f32 kLogoWidth{ 11.0f };
    static constexpr f32 kButtonHeight{ 2.25f };
    static constexpr f32 kSearchHeight{ 2.1f };
    static constexpr f32 kRowHeight{ 2.1f };
    static constexpr f32 kRowIcon{ 2.3f }; /**< from a row's left to its text */
    static constexpr f32 kRounding{ 0.35f };
    static constexpr f32 kPadding{ 0.75f };

    static constexpr f32 kHeroHeight{ 17.0f };
    static constexpr f32 kHeroTitle{ 1.65f };
    static constexpr f32 kPageTitle{ 1.75f };
    static constexpr f32 kShadeHeight{ 9.0f };
    static constexpr f32 kPrimaryPadding{ 1.4f };

    static constexpr f32 kCardWidth{ 12.5f };
    static constexpr f32 kCardPicture{ 7.4f };
    static constexpr f32 kDemoWidth{ 18.0f };
    static constexpr f32 kDemoPicture{ 10.7f };
    static constexpr f32 kProjectPictureWidth{ 8.0f };
    static constexpr f32 kStepPictureWidth{ 16.5f };
    static constexpr f32 kStepHeight{ 9.0f };
    static constexpr f32 kReadingWidth{ 52.0f };
    static constexpr f32 kSearchWidth{ 16.0f };
    static constexpr f32 kChipPadding{ 1.1f };

    // Over a project it leaves this much of the panels to see.
    static constexpr f32 kWorkspaceMargin{ 32.0f };

    static constexpr f32 kPreviewAspectRatio{ 16.0f / 9.0f };
    static constexpr u32 kPicturesPerFrame{ 2 };
    static constexpr ImU32 kShade{ IM_COL32( 12, 12, 12, 225 ) };
    static constexpr ImU32 kOnPicture{ IM_COL32( 255, 255, 255, 255 ) };
    static constexpr ImU32 kQuietOnPicture{ IM_COL32( 208, 208, 208, 255 ) };

    // Registered by the editor from its configuration.
    static constexpr cstr kSplashVariable{ "editor.splash" };
    static constexpr cstr kLogoVariable{ "editor.home_logo" };
    static constexpr cstr kVersionVariable{ "engine.version" };

    static constexpr cstr kDocumentationUrl{ "https://katebea.github.io/Mikoto-Website/" };
    static constexpr cstr kSourceUrl{ "https://github.com/kateBea/Mikoto" };
    static constexpr cstr kReleasesUrl{ "https://github.com/kateBea/Mikoto/releases" };
    static constexpr cstr kProblemUrl{ "https://github.com/kateBea/Mikoto/issues/new" };

    // On the first page, by folder. Those that aren't there are left out.
    static constexpr eastl::array kPicks{ "Tanegashima_Highlands", "Character_Lab", "Kenney_Platformer_3D", "Decals", "River", "Weather_Cycle" };

    struct FirstStep {
        cstr mTitleKey{};
        cstr mTextKey{};
        cstr mDemo{}; /**< folder */
    };

    static constexpr eastl::array kFirstSteps{
        FirstStep{ "home_step_scene", "home_step_scene_text", "Prefab_Playground" },
        FirstStep{ "home_step_model", "home_step_model_text", "Skeletal_Animation" },
        FirstStep{ "home_step_script", "home_step_script_text", "Scripting_Basic" },
        FirstStep{ "home_step_game", "home_step_game_text", "Scene_Flow" },
    };

    static constexpr eastl::array kWeekdayKeys{
        "home_sunday", "home_monday", "home_tuesday", "home_wednesday", "home_thursday", "home_friday", "home_saturday",
    };

    static auto GetUnit() -> f32 {
        return ImGui::GetFontSize();
    }

    static auto GetStrongFont() -> ImFont * {
        auto *font{ imgui::ImGuiService::Get()->GetStrongFont() };
        return font ? font : ImGui::GetFont();
    }

    static auto Exists( const filesystem::Path &path ) -> bool {
        std::error_code error{};
        return std::filesystem::is_regular_file( path.GetPathTyped<std::filesystem::path>(), error );
    }

    // "Today, 03:12", "Yesterday, 18:40", "Monday", and "2026-12-15" for what is longer ago; empty for no time.
    static auto FormatWhen( const i64 time ) -> eastl::string {
        static constexpr i64 kNanosecondsPerSecond{ 1'000'000'000 };
        static constexpr i64 kSecondsPerDay{ 86'400 };
        static constexpr i64 kDaysPerWeek{ 7 };

        SDL_DateTime date{};
        SDL_DateTime today{};
        SDL_Time now{};

        if ( time == 0 || !SDL_TimeToDateTime( static_cast<SDL_Time>( time ), &date, true ) || !SDL_GetCurrentTime( &now ) || !SDL_TimeToDateTime( now, &today, true ) ) {
            return {};
        }

        // Days since 1970 on the local clock.
        const auto getDay{ []( const i64 nanoseconds, const SDL_DateTime &local ) {
            return ( nanoseconds / kNanosecondsPerSecond + local.utc_offset ) / kSecondsPerDay;
        } };

        const auto age{ getDay( now, today ) - getDay( time, date ) };
        const auto clock{ string::Format( "{:02}:{:02}", date.hour, date.minute ) };

        if ( age == 0 || age == 1 ) {
            return string::Format( "{}, {}", MKT_LOC( age == 0 ? "home_today" : "home_yesterday" ), clock );
        }

        if ( age > 1 && age < kDaysPerWeek ) {
            return MKT_LOC( kWeekdayKeys[static_cast<usize>( date.day_of_week ) % kWeekdayKeys.size()] );
        }

        return string::Format( "{:04}-{:02}-{:02}", date.year, date.month, date.day );
    }

    // Text at a place of the draw list, cut off at the right.
    static auto AddText( ImDrawList &draw, ImFont *font, const f32 size, const ImVec2 &position, const f32 right, const ImU32 color, const eastl::string &text ) -> void {
        const ImVec4 clip{ position.x, position.y, right, position.y + size * 1.5f };
        draw.AddText( font, size, position, color, text.c_str(), nullptr, 0.0f, &clip );
    }

    // The one thing a page wants to be pressed, in the accent color.
    static auto PrimaryButton( const eastl::string &label, const ImVec2 &size ) -> bool {
        const auto accent{ imgui::GetColor( imgui::ThemeColor::eAccent ) };
        const auto lighten{ []( const ImVec4 &color, const f32 amount ) {
            return ImVec4{ glm::mix( color.x, 1.0f, amount ), glm::mix( color.y, 1.0f, amount ), glm::mix( color.z, 1.0f, amount ), color.w };
        } };

        const imgui::ImGuiScopedColor button{ ImGuiCol_Button, accent };
        const imgui::ImGuiScopedColor hovered{ ImGuiCol_ButtonHovered, lighten( accent, 0.2f ) };
        const imgui::ImGuiScopedColor active{ ImGuiCol_ButtonActive, lighten( accent, 0.35f ) };
        const imgui::ImGuiScopedColor text{ ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eAccentText ) };
        const bool isPressed{ ImGui::Button( label.c_str(), size ) };
        imgui::SetCursorHandOnLastItemHovered();
        return isPressed;
    }

    // An icon and a name over the whole width.
    static auto SideRow( const cstr id, const cstr icon, const eastl::string &name, const bool isSelected ) -> bool {
        const auto unit{ GetUnit() };
        const ImVec2 size{ glm::max( ImGui::GetContentRegionAvail().x, 1.0f ), kRowHeight * unit };
        const auto corner{ ImGui::GetCursorScreenPos() };
        const bool isPressed{ ImGui::InvisibleButton( id, size ) };
        const bool isHovered{ ImGui::IsItemHovered() };
        imgui::SetCursorHandOnLastItemHovered();

        auto &draw{ *ImGui::GetWindowDrawList() };

        if ( isSelected || isHovered ) {
            draw.AddRectFilled( corner, { corner.x + size.x, corner.y + size.y }, ImGui::GetColorU32( isSelected ? ImGuiCol_ButtonHovered : ImGuiCol_Button ), kRounding * unit );
        }

        const auto color{ ImGui::GetColorU32( ImGuiCol_Text, isSelected || isHovered ? 1.0f : 0.8f ) };
        const auto top{ corner.y + ( size.y - unit ) * 0.5f };
        draw.AddText( { corner.x + kPadding * unit, top }, color, icon );
        AddText( draw, ImGui::GetFont(), unit, { corner.x + kRowIcon * unit, top }, corner.x + size.x, color, name );
        return isPressed;
    }

    // Colored text that can be pressed, at the right end of a heading.
    static auto HeadingWithLink( const cstr titleKey, const cstr linkKey ) -> bool {
        const auto unit{ GetUnit() };
        const auto corner{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto &link{ MKT_LOC( linkKey ) };
        const auto linkWidth{ ImGui::CalcTextSize( link.c_str() ).x };
        auto &draw{ *ImGui::GetWindowDrawList() };

        AddText( draw, GetStrongFont(), unit * 1.1f, corner, corner.x + width - linkWidth, ImGui::GetColorU32( ImGuiCol_Text ), MKT_LOC( titleKey ) );
        ImGui::SetCursorScreenPos( { corner.x + width - linkWidth, corner.y } );
        const bool isPressed{ ImGui::InvisibleButton( linkKey, { linkWidth, unit * 1.3f } ) };
        imgui::SetCursorHandOnLastItemHovered();
        draw.AddText( { corner.x + width - linkWidth, corner.y }, imgui::GetColorU32( imgui::ThemeColor::eAccent, ImGui::IsItemHovered() ? 1.0f : 0.85f ), link.c_str() );
        return isPressed;
    }

    // Goes on below an item that others were put on top of. The place includes the spacing already.
    static auto ContinueAt( const ImVec2 &place ) -> void {
        ImGui::SetCursorScreenPos( { place.x, place.y - ImGui::GetStyle().ItemSpacing.y } );
        ImGui::Dummy( { 0.0f, 0.0f } );
    }

    static auto PageTitle( const eastl::string &title ) -> void {
        const imgui::ImGuiScopedTextFont font{ GetStrongFont(), ImGui::GetStyle().FontSizeBase * kPageTitle };
        ImGui::TextUnformatted( title.c_str() );
    }

    static auto GetColumnCount( const f32 width, const f32 preferred, const f32 gap ) -> i32 {
        return glm::max( 1, static_cast<i32>( ( width + gap ) / ( preferred + gap ) ) );
    }

    // ---------------------------------------------------------------- state

    auto HomeScreen::Open( const HomePage page ) -> void {
        Close();
        GoTo( page );
        mIsVisible = true;
    }

    auto HomeScreen::Close() -> void {
        ReleasePictures();
        mIsVisible = false;
        mIsLoaded = false;
    }

    auto HomeScreen::IsOpen() const -> bool {
        return mIsVisible;
    }

    auto HomeScreen::GetRecentProjects() -> RecentProjects & {
        return mRecent;
    }

    auto HomeScreen::GetChosenProject() const -> const filesystem::Path & {
        return mChosen;
    }

    auto HomeScreen::GoTo( const HomePage page ) -> void {
        mPage = page;
        mDemo.clear();
        mGuide.clear();
        mSearch.Clear();
    }

    auto HomeScreen::Choose( const filesystem::Path &project ) -> void {
        mChosen = project;
        mAction = HomeAction::eOpenChosenProject;
    }

    auto HomeScreen::ReleasePictures() -> void {
        for ( auto &[path, picture]: mPictures ) {
            mRetired.push_back( eastl::move( picture ) );
        }

        mPictures.clear();
    }

    auto HomeScreen::Reload() -> void {
        MKT_BEGIN_PROFILER();
        mRecent = RecentProjects::Load();
        mProjects.clear();

        for ( const auto &entry: mRecent.GetProjects() ) {
            const auto folder{ entry.mPath.GetPathTyped<std::filesystem::path>().parent_path().u8string() };
            mProjects.push_back( {
                .mEntry = entry,
                .mPreview = RecentProjects::FindPreview( entry.mPath ),
                .mFolder = reinterpret_cast<const char *>( folder.c_str() ),
                .mExists = Exists( entry.mPath ),
            } );
        }

        mCatalog.Refresh();
        mIsLoaded = true;
    }

    auto HomeScreen::GetPicture( const filesystem::Path &file ) -> renderer::rhi::TextureHandle {
        const eastl::string key{ file.GetC_Str() };

        if ( const auto found{ mPictures.find( key ) }; found != mPictures.end() ) {
            return found->second;
        }

        // The rest comes in the next frames, so that the window shows at once.
        if ( mPicturesToRead == 0 ) {
            return {};
        }

        --mPicturesToRead;
        return mPictures[key] = LoadPreviewTexture( mDevice, file, "Home screen picture" );
    }

    // ---------------------------------------------------------------- window

    auto HomeScreen::Draw( renderer::rhi::IGpuDevice *device, const ImVec2 position, const ImVec2 size, const bool hasWorkspace ) -> HomeAction {
        MKT_BEGIN_PROFILER();

        // Textures let go of during the last frame have been drawn for the last time.
        mRetired.clear();

        if ( !mIsVisible && hasWorkspace ) {
            // It was all there is until just now.
            if ( mIsLoaded ) {
                Open();
                Close();
            }

            return HomeAction::eNone;
        }

        if ( !mIsLoaded ) {
            Reload();
        }

        mDevice = device;
        mPicturesToRead = kPicturesPerFrame;
        mAction = HomeAction::eNone;

        // The whole area by itself, otherwise the size its own window would have.
        const ImVec2 windowSize{
            hasWorkspace ? glm::clamp( static_cast<f32>( kHomeWindowWidth ), 1.0f, glm::max( 1.0f, size.x - kWorkspaceMargin ) ) : glm::max( 1.0f, size.x ),
            hasWorkspace ? glm::clamp( static_cast<f32>( kHomeWindowHeight ), 1.0f, glm::max( 1.0f, size.y - kWorkspaceMargin ) ) : glm::max( 1.0f, size.y ),
        };

        ImGuiWindowFlags flags{
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
        };

        // Not with NoBringToFrontOnFocus: ImGui would put it behind the window that the panels are docked in.
        if ( !hasWorkspace ) {
            flags |= ImGuiWindowFlags_NoTitleBar;
        }

        ImGui::SetNextWindowViewport( ImGui::GetMainViewport()->ID );
        ImGui::SetNextWindowPos( { position.x + ( size.x - windowSize.x ) * 0.5f, position.y + ( size.y - windowSize.y ) * 0.5f }, ImGuiCond_Always );
        ImGui::SetNextWindowSize( windowSize, ImGuiCond_Always );

        const PopupStyle style{};
        bool isOpen{ true };
        bool isFocused{};

        {
            const imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_WindowRounding, hasWorkspace ? ImGui::GetStyle().WindowRounding : 0.0f };
            const imgui::ImGuiScopedStyleVar border{ ImGuiStyleVar_WindowBorderSize, hasWorkspace ? ImGui::GetStyle().WindowBorderSize : 0.0f };
            const auto title{ MKT_LOC( "home_page_home" ) + "###HomeScreen" };

            // Its parts reach the window's edges. The menus and tips that open from them keep the usual room.
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
            const bool isVisible{ imgui::BeginWindow( title.c_str(), hasWorkspace ? &isOpen : nullptr, flags ) };
            ImGui::PopStyleVar();

            if ( isVisible ) {
                DrawSide();
                ImGui::SameLine( 0.0f, 0.0f );
                DrawPage();
            }

            isFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows );
            ImGui::End();
        }

        // Back to the list of demos first. Without a project there is nothing to go back to.
        if ( isFocused && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            if ( !mDemo.empty() ) {
                mDemo.clear();
            }
            else {
                isOpen = !hasWorkspace;
            }
        }

        if ( auto removed{ eastl::exchange( mRemoved, {} ) }; !removed.IsEmpty() ) {
            mRecent.Remove( removed );
            Reload();
        }

        // By itself it stays behind the dialogs that follow.
        if ( hasWorkspace && ( mAction != HomeAction::eNone || !isOpen ) ) {
            Close();
        }

        return mAction;
    }

    auto HomeScreen::DrawSide() -> void {
        const auto unit{ GetUnit() };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ kSidePadding * unit, kSidePadding * unit } };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 0.5f * unit, 0.4f * unit } };
        const imgui::ImGuiScopedColor background{ ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_MenuBarBg ) };

        if ( ImGui::BeginChild( "##HomeSide", { kSideWidth * unit, 0.0f }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            const auto width{ ImGui::GetContentRegionAvail().x };
            const filesystem::Path logo{ CVarRegistry::Get()->GetValue<eastl::string>( kLogoVariable, "" ) };
            ImGui::Dummy( { 0.0f, 0.4f * unit } );

            if ( const auto picture{ GetPicture( logo ) } ) {
                const ImVec2 size{ kLogoWidth * unit, kLogoWidth * unit * as<f32>( picture->GetHeight() ) / as<f32>( picture->GetWidth() ) };
                const auto corner{ ImGui::GetCursorScreenPos() };
                const ImVec2 minimum{ corner.x + ( width - size.x ) * 0.5f, corner.y };
                ImGui::GetWindowDrawList()->AddImage( imgui::ImGuiService::Get()->GetTextureID( picture ), minimum, { minimum.x + size.x, minimum.y + size.y } );
                ImGui::Dummy( { width, size.y } );
            }
            else {
                PageTitle( "Mikoto" );
            }

            ImGui::Dummy( { 0.0f, 0.7f * unit } );

            const ImVec2 buttonSize{ width, kButtonHeight * unit };

            if ( PrimaryButton( string::Format( "{}  {}", ICON_MD_ADD, MKT_LOC( "home_new_project" ) ), buttonSize ) ) {
                mAction = HomeAction::eNewProject;
            }

            if ( imgui::widget::AccentButton( string::Format( "{}  {}", ICON_MD_FOLDER_OPEN, MKT_LOC( "home_open_project" ) ).c_str(), buttonSize ) ) {
                mAction = HomeAction::eOpenProject;
            }

            imgui::SetCursorHandOnLastItemHovered();

            if ( imgui::widget::AccentButton( string::Format( "{}  {}", ICON_MD_VIEW_IN_AR, MKT_LOC( "home_open_scene_file" ) ).c_str(), buttonSize ) ) {
                mAction = HomeAction::eOpenSceneFile;
            }

            imgui::SetCursorHandOnLastItemHovered();
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "scene_viewer_description" ).c_str() );
            ImGui::Dummy( { 0.0f, 0.5f * unit } );

            const auto page{ [this]( const cstr id, const cstr icon, const cstr nameKey, const HomePage which ) {
                if ( SideRow( id, icon, MKT_LOC( nameKey ), mPage == which ) ) {
                    GoTo( which );
                }
            } };

            page( "##Home", ICON_MD_HOME, "home_page_home", HomePage::eHome );
            page( "##Projects", ICON_MD_FOLDER, "home_page_projects", HomePage::eProjects );

            if ( !mCatalog.GetDemos().empty() ) {
                page( "##Demos", ICON_MD_GRID_VIEW, "home_page_demos", HomePage::eDemos );
                page( "##Start", ICON_MD_FLAG, "home_page_start", HomePage::eGettingStarted );
            }

            ImGui::Dummy( { 0.0f, 0.5f * unit } );
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + kPadding * unit );
            imgui::widget::StrongText( MKT_LOC( "home_help" ).c_str() );

            const auto link{ []( const cstr id, const cstr icon, const cstr nameKey, const cstr url ) {
                if ( SideRow( id, icon, MKT_LOC( nameKey ), false ) ) {
                    filesystem::OpenInBrowser( url );
                }
            } };

            link( "##Documentation", ICON_MD_DESCRIPTION, "home_documentation", kDocumentationUrl );
            link( "##Source", ICON_MD_CODE, "home_source", kSourceUrl );
            link( "##Releases", ICON_MD_NEW_RELEASES, "home_releases", kReleasesUrl );
            link( "##Problem", ICON_MD_BUG_REPORT, "home_problem", kProblemUrl );

            const auto version{ string::Format( "{} {}", MKT_LOC( "home_version" ), CVarRegistry::Get()->GetValue<eastl::string>( kVersionVariable, "" ) ) };
            const auto bottom{ ImGui::GetWindowHeight() - kSidePadding * unit - unit };

            // Only where there is room below the links.
            if ( bottom > ImGui::GetCursorPosY() ) {
                ImGui::SetCursorPos( { ( kSidePadding + kPadding ) * unit, bottom } );
                ImGui::TextDisabled( "%s", version.c_str() );
            }
        }

        ImGui::EndChild();
    }

    auto HomeScreen::DrawPage() -> void {
        const auto unit{ GetUnit() };
        const auto popupPadding{ ImGui::GetStyle().WindowPadding };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ kPagePaddingX * unit, kPagePaddingY * unit } };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ kGap * unit, kGap * unit } };

        // Each page, and each guide, is scrolled by itself.
        ImGui::PushID( static_cast<int>( mPage ) );
        ImGui::PushID( mDemo.c_str() );

        if ( ImGui::BeginChild( "##HomePage", { 0.0f, 0.0f }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            // Menus and tips keep their own.
            const imgui::ImGuiScopedStyleVar inner{ ImGuiStyleVar_WindowPadding, popupPadding };

            switch ( mPage ) {
                case HomePage::eHome:
                    DrawHome();
                    break;
                case HomePage::eProjects:
                    DrawProjects();
                    break;
                case HomePage::eDemos:
                    if ( const auto *demo{ mCatalog.Find( mDemo ) } ) {
                        DrawDemo( *demo );
                    }
                    else {
                        DrawDemos();
                    }
                    break;
                case HomePage::eGettingStarted:
                    DrawGettingStarted();
                    break;
            }
        }

        ImGui::EndChild();
        ImGui::PopID();
        ImGui::PopID();
    }

    // ---------------------------------------------------------------- parts

    auto HomeScreen::DrawCard( const cstr id, const filesystem::Path &picture, const eastl::string &title, const eastl::string &text, const ImVec2 size, const f32 pictureHeight,
        const bool isDimmed ) -> bool {
        const auto unit{ GetUnit() };
        const auto corner{ ImGui::GetCursorScreenPos() };
        const ImVec2 end{ corner.x + size.x, corner.y + size.y };
        const bool isPressed{ ImGui::InvisibleButton( id, size ) };
        imgui::SetCursorHandOnLastItemHovered();

        if ( !ImGui::IsItemVisible() ) {
            return isPressed;
        }

        const auto padding{ kPadding * unit };
        auto &draw{ *ImGui::GetWindowDrawList() };
        draw.AddRectFilled( corner, end, ImGui::GetColorU32( ImGui::IsItemHovered() ? ImGuiCol_ButtonHovered : ImGuiCol_Button ), kRounding * unit );
        DrawPreviewImage( &draw, corner, { end.x, corner.y + pictureHeight }, GetPicture( picture ), kRounding * unit, ImDrawFlags_RoundCornersTop );

        const ImVec2 titleAt{ corner.x + padding, corner.y + pictureHeight + padding * 0.8f };
        AddText( draw, GetStrongFont(), unit, titleAt, end.x - padding, ImGui::GetColorU32( isDimmed ? ImGuiCol_TextDisabled : ImGuiCol_Text ), title );

        if ( !text.empty() ) {
            draw.PushClipRect( corner, { end.x, end.y - padding * 0.5f }, true );
            draw.AddText( ImGui::GetFont(), unit * 0.875f, { titleAt.x, titleAt.y + unit * 1.35f }, ImGui::GetColorU32( ImGuiCol_Text, 0.65f ), text.c_str(), nullptr, size.x - padding * 2.0f );
            draw.PopClipRect();
        }

        return isPressed;
    }

    auto HomeScreen::DrawProjectDetails( const Project &project ) -> void {
        const auto opened{ FormatWhen( project.mEntry.mOpenedAt ) };
        const auto saved{ project.mEntry.mSavedAt == 0 ? MKT_LOC( "start_screen_not_saved" )
                                                       : MKT_LOC( "start_screen_last_saved" ) + ": " + FormatWhen( project.mEntry.mSavedAt ) };
        imgui::widget::ItemTooltip( "%s\n%s: %s\n%s", project.mFolder.c_str(), MKT_LOC( "start_screen_last_opened" ).c_str(), opened.c_str(), saved.c_str() );

        // The page's gaps are for cards.
        const PopupStyle style{};

        if ( !ImGui::BeginPopupContextItem() ) {
            return;
        }

        ImGui::BeginDisabled( !project.mExists );

        if ( ImGui::MenuItem( MKT_LOC( "start_screen_open" ).c_str() ) ) {
            Choose( project.mEntry.mPath );
        }

        if ( ImGui::MenuItem( MKT_LOC( "start_screen_show_in_explorer" ).c_str() ) ) {
            filesystem::OpenInExplorer( filesystem::Path{ project.mFolder } );
        }

        ImGui::EndDisabled();

        if ( ImGui::MenuItem( MKT_LOC( "start_screen_remove" ).c_str() ) ) {
            mRemoved = project.mEntry.mPath;
        }

        ImGui::EndPopup();
    }

    // ---------------------------------------------------------------- home

    auto HomeScreen::DrawHome() -> void {
        const auto unit{ GetUnit() };
        const auto gap{ kGap * unit };

        if ( mProjects.empty() ) {
            DrawWelcome();
        }
        else {
            DrawLastProject();
        }

        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto columns{ GetColumnCount( width, kCardWidth * unit, gap ) };
        const auto cardWidth{ ( width - gap * static_cast<f32>( columns - 1 ) ) / static_cast<f32>( columns ) };

        // The one above is the first.
        if ( mProjects.size() > 1 ) {
            ImGui::Dummy( { 0.0f, 0.2f * unit } );

            if ( HeadingWithLink( "start_screen_recent", "home_show_all" ) ) {
                GoTo( HomePage::eProjects );
                return;
            }

            const auto last{ glm::min( mProjects.size(), static_cast<usize>( columns ) + 1 ) };

            for ( usize index{ 1 }; index < last; ++index ) {
                const auto &project{ mProjects[index] };

                if ( index > 1 ) {
                    ImGui::SameLine();
                }

                if ( DrawCard( project.mEntry.mPath.GetC_Str(), project.mPreview, project.mEntry.mName, project.mExists ? FormatWhen( project.mEntry.mOpenedAt ) : MKT_LOC( "start_screen_missing" ),
                         { cardWidth, ( kCardPicture + 3.6f ) * unit }, kCardPicture * unit, !project.mExists ) && project.mExists ) {
                    Choose( project.mEntry.mPath );
                }

                DrawProjectDetails( project );
            }
        }

        i32 shown{};

        for ( const auto *folder: kPicks ) {
            const auto *demo{ mCatalog.Find( folder ) };

            if ( !demo || shown == columns ) {
                continue;
            }

            if ( shown == 0 ) {
                ImGui::Dummy( { 0.0f, 0.2f * unit } );

                if ( HeadingWithLink( "home_picks", "home_all_demos" ) ) {
                    GoTo( HomePage::eDemos );
                    return;
                }
            }
            else {
                ImGui::SameLine();
            }

            if ( DrawCard( folder, demo->mPreview, demo->GetTitle(), {}, { cardWidth, ( kCardPicture + 2.3f ) * unit }, kCardPicture * unit ) ) {
                GoTo( HomePage::eDemos );
                mDemo = folder;
                mGuide = demo->ReadGuide();
                return;
            }

            ++shown;
        }
    }

    // A large picture with text over its lower part.
    static auto DrawHero( ImDrawList &draw, const ImVec2 &corner, const ImVec2 &size, const renderer::rhi::TextureHandle &picture, const eastl::string &title, const eastl::string &text,
        const f32 textWidth ) -> void {
        const auto unit{ GetUnit() };
        const auto rounding{ kRounding * unit };
        const auto padding{ kPadding * unit * 1.7f };
        // Whole pixels: otherwise the picture shows below its shade as a thin line.
        const ImVec2 end{ glm::floor( corner.x + size.x ), glm::floor( corner.y + size.y ) };
        DrawPreviewImage( &draw, corner, end, picture, rounding );
        DrawPreviewShade( &draw, { corner.x, end.y - kShadeHeight * unit }, end, kShade, rounding );

        const auto textHeight{ ImGui::CalcTextSize( text.c_str(), nullptr, false, textWidth ).y };
        const auto top{ end.y - padding - textHeight };
        draw.AddText( ImGui::GetFont(), unit, { corner.x + padding, top }, kQuietOnPicture, text.c_str(), nullptr, textWidth );
        AddText( draw, GetStrongFont(), unit * kHeroTitle, { corner.x + padding, top - unit * ( kHeroTitle + 0.6f ) }, corner.x + padding + textWidth, kOnPicture, title );
    }

    auto HomeScreen::DrawLastProject() -> void {
        const auto unit{ GetUnit() };
        const auto &project{ mProjects.front() };
        const auto corner{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ ImGui::GetContentRegionAvail().x, kHeroHeight * unit };
        const auto padding{ kPadding * unit * 1.7f };
        const auto &label{ MKT_LOC( "home_continue" ) };
        const ImVec2 buttonSize{ ImGui::CalcTextSize( label.c_str() ).x + kPrimaryPadding * unit * 2.0f, kButtonHeight * unit };

        // Without a picture yet, say when one comes.
        eastl::string text{ project.mFolder };

        if ( const auto when{ FormatWhen( project.mEntry.mOpenedAt ) }; !when.empty() ) {
            text += "  ·  " + when;
        }

        if ( !project.mExists ) {
            text += "\n" + MKT_LOC( "start_screen_missing" );
        }
        else if ( project.mPreview.IsEmpty() ) {
            text += "\n" + MKT_LOC( "start_screen_no_preview" );
        }

        // The button is over the picture and takes the mouse first.
        ImGui::SetNextItemAllowOverlap();

        if ( ImGui::InvisibleButton( "##LastProject", size ) && project.mExists ) {
            Choose( project.mEntry.mPath );
        }

        DrawProjectDetails( project );
        const auto next{ ImGui::GetCursorScreenPos() };
        DrawHero( *ImGui::GetWindowDrawList(), corner, size, GetPicture( project.mPreview ), project.mEntry.mName, text, size.x - buttonSize.x - padding * 3.0f );

        ImGui::SetCursorScreenPos( { corner.x + size.x - padding - buttonSize.x, corner.y + size.y - padding - buttonSize.y } );
        ImGui::BeginDisabled( !project.mExists );

        if ( PrimaryButton( label, buttonSize ) ) {
            Choose( project.mEntry.mPath );
        }

        ImGui::EndDisabled();
        ContinueAt( next );
    }

    auto HomeScreen::DrawWelcome() -> void {
        const auto unit{ GetUnit() };
        const auto corner{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ ImGui::GetContentRegionAvail().x, kHeroHeight * unit };
        const filesystem::Path picture{ CVarRegistry::Get()->GetValue<eastl::string>( kSplashVariable, "" ) };
        ImGui::Dummy( size );
        DrawHero( *ImGui::GetWindowDrawList(), corner, size, GetPicture( picture ), MKT_LOC( "editor_layer_welcome_to_mikoto" ), MKT_LOC( "home_welcome_text" ), size.x * 0.7f );
    }

    // ---------------------------------------------------------------- projects

    auto HomeScreen::DrawProjects() -> void {
        const auto unit{ GetUnit() };
        PageTitle( MKT_LOC( "home_page_projects" ) );
        ImGui::SameLine( glm::max( ImGui::GetContentRegionMax().x - kSearchWidth * unit, 0.0f ) );
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ ImGui::GetStyle().FramePadding.x, ( kSearchHeight - 1.0f ) * 0.5f * unit } };
        ImGui::SetNextItemWidth( kSearchWidth * unit );

        if ( ImGui::InputTextWithHint( "##ProjectSearch", MKT_LOC( "home_search" ).c_str(), mSearch.InputBuf, IM_ARRAYSIZE( mSearch.InputBuf ) ) ) {
            mSearch.Build();
        }

        bool isEmpty{ true };

        for ( const auto &project: mProjects ) {
            if ( mSearch.PassFilter( ( project.mEntry.mName + "\n" + project.mFolder ).c_str() ) ) {
                DrawProject( project );
                isEmpty = false;
            }
        }

        if ( isEmpty ) {
            ImGui::TextDisabled( "%s", MKT_LOC( mProjects.empty() ? "home_no_projects" : "home_no_matches" ).c_str() );
        }
    }

    auto HomeScreen::DrawProject( const Project &project ) -> void {
        const auto unit{ GetUnit() };
        const auto inset{ 0.5f * unit };
        const ImVec2 picture{ kProjectPictureWidth * unit, kProjectPictureWidth * unit / kPreviewAspectRatio };
        const auto corner{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ ImGui::GetContentRegionAvail().x, picture.y + inset * 2.0f };
        const ImVec2 end{ corner.x + size.x, corner.y + size.y };
        ImGui::PushID( project.mEntry.mPath.GetC_Str() );

        // Its buttons are over the row and take the mouse first.
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "##Project", size );
        const bool isLit{ ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenOverlappedByItem ) };

        if ( project.mExists && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            Choose( project.mEntry.mPath );
        }

        DrawProjectDetails( project );
        const auto next{ ImGui::GetCursorScreenPos() };
        auto &draw{ *ImGui::GetWindowDrawList() };
        draw.AddRectFilled( corner, end, ImGui::GetColorU32( isLit ? ImGuiCol_ButtonHovered : ImGuiCol_Button ), kRounding * unit );

        const ImVec2 pictureAt{ corner.x + inset, corner.y + inset };
        DrawPreviewImage( &draw, pictureAt, { pictureAt.x + picture.x, pictureAt.y + picture.y }, GetPicture( project.mPreview ), kRounding * unit );

        const auto &openLabel{ MKT_LOC( "start_screen_open" ) };
        const auto buttonHeight{ 2.0f * unit };
        const ImVec2 openSize{ ImGui::CalcTextSize( openLabel.c_str() ).x + kPrimaryPadding * unit * 2.0f, buttonHeight };
        const ImVec2 openAt{ end.x - unit - openSize.x, corner.y + ( size.y - buttonHeight ) * 0.5f };
        const ImVec2 removeAt{ openAt.x - inset - buttonHeight, openAt.y };

        const auto when{ FormatWhen( project.mEntry.mOpenedAt ) };
        const auto whenWidth{ ImGui::CalcTextSize( when.c_str() ).x };
        const auto whenAt{ removeAt.x - unit - whenWidth };
        const auto quiet{ ImGui::GetColorU32( ImGuiCol_Text, 0.65f ) };
        const auto left{ pictureAt.x + picture.x + unit };
        const auto middle{ corner.y + size.y * 0.5f };

        AddText( draw, GetStrongFont(), unit, { left, middle - unit * 1.3f }, whenAt - unit, ImGui::GetColorU32( project.mExists ? ImGuiCol_Text : ImGuiCol_TextDisabled ), project.mEntry.mName );
        AddText( draw, ImGui::GetFont(), unit * 0.9f, { left, middle + unit * 0.3f }, whenAt - unit, project.mExists ? quiet : imgui::GetColorU32( imgui::ThemeColor::eWarning ),
            project.mExists ? project.mFolder : MKT_LOC( "start_screen_missing" ) );
        draw.AddText( { whenAt, middle - unit * 0.5f }, quiet, when.c_str() );

        ImGui::SetCursorScreenPos( removeAt );

        if ( imgui::widget::IconButton( "##Remove", ICON_MD_CLOSE, { buttonHeight, buttonHeight } ) ) {
            mRemoved = project.mEntry.mPath;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "start_screen_remove" ).c_str() );
        ImGui::SetCursorScreenPos( openAt );
        ImGui::BeginDisabled( !project.mExists );

        if ( PrimaryButton( openLabel, openSize ) ) {
            Choose( project.mEntry.mPath );
        }

        ImGui::EndDisabled();
        ContinueAt( next );
        ImGui::PopID();
    }

    // ---------------------------------------------------------------- demos

    static auto GetChipWidth( const eastl::string &name ) -> f32 {
        return ImGui::CalcTextSize( name.c_str() ).x + kChipPadding * GetUnit() * 2.0f;
    }

    // One of a few choices, as a pill.
    static auto Chip( const cstr id, const eastl::string &name, const bool isSelected ) -> bool {
        const auto unit{ GetUnit() };
        const imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, kButtonHeight * unit * 0.5f };
        const auto text{ ImGui::GetStyleColorVec4( isSelected ? ImGuiCol_WindowBg : ImGuiCol_Text ) };
        const auto filled{ ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
        const imgui::ImGuiScopedColor ink{ ImGuiCol_Text, text };
        const imgui::ImGuiScopedColor button{ ImGuiCol_Button, isSelected ? filled : ImGui::GetStyleColorVec4( ImGuiCol_Button ) };
        const imgui::ImGuiScopedColor hovered{ ImGuiCol_ButtonHovered, isSelected ? filled : ImGui::GetStyleColorVec4( ImGuiCol_ButtonHovered ) };
        const bool isPressed{ ImGui::Button( ( name + "###" + id ).c_str(), { GetChipWidth( name ), kButtonHeight * unit } ) };
        imgui::SetCursorHandOnLastItemHovered();
        return isPressed;
    }

    auto HomeScreen::DrawDemos() -> void {
        const auto unit{ GetUnit() };
        const auto gap{ kGap * unit };
        const auto groups{ mCatalog.GetGroups() };
        const auto demos{ mCatalog.GetDemos() };

        const auto hasDemos{ [&]( const usize group ) {
            return eastl::any_of( demos.begin(), demos.end(), [&]( const Demo &demo ) { return demo.mGroup == group; } );
        } };

        bool isFirst{ true };

        for ( usize group{}; group < groups.size(); ++group ) {
            if ( !hasDemos( group ) ) {
                continue;
            }

            // In a narrow window they go on in the next line.
            const auto &name{ MKT_LOC( groups[group].mTitleKey ) };

            if ( !eastl::exchange( isFirst, false ) && ImGui::GetItemRectMax().x + gap + GetChipWidth( name ) < ImGui::GetWindowPos().x + ImGui::GetContentRegionMax().x ) {
                ImGui::SameLine();
            }

            if ( Chip( groups[group].mTitleKey.c_str(), name, group == mGroup && !mSearch.IsActive() ) ) {
                mGroup = group;
                mSearch.Clear();
            }
        }

        const bool isSearching{ mSearch.IsActive() };
        const auto &titleKey{ groups[glm::min( mGroup, groups.size() - 1 )].mTitleKey };
        PageTitle( isSearching ? MKT_LOC( "home_page_demos" ) : MKT_LOC( titleKey + "_headline" ) );
        ImGui::SameLine( glm::max( ImGui::GetContentRegionMax().x - kSearchWidth * unit, 0.0f ) );
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ ImGui::GetStyle().FramePadding.x, ( kSearchHeight - 1.0f ) * 0.5f * unit } };
        ImGui::SetNextItemWidth( kSearchWidth * unit );

        if ( ImGui::InputTextWithHint( "##DemoSearch", MKT_LOC( "home_search_demos" ).c_str(), mSearch.InputBuf, IM_ARRAYSIZE( mSearch.InputBuf ) ) ) {
            mSearch.Build();
        }

        if ( !isSearching ) {
            ImGui::TextDisabled( "%s", MKT_LOC( titleKey + "_text" ).c_str() );
        }

        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto columns{ GetColumnCount( width, kDemoWidth * unit, gap ) };
        const auto cardWidth{ ( width - gap * static_cast<f32>( columns - 1 ) ) / static_cast<f32>( columns ) };
        i32 shown{};

        for ( const auto &demo: demos ) {
            // A search looks through all groups.
            if ( isSearching ? !mSearch.PassFilter( ( demo.GetTitle() + "\n" + demo.GetDescription() ).c_str() ) : demo.mGroup != mGroup ) {
                continue;
            }

            if ( shown % columns != 0 ) {
                ImGui::SameLine();
            }

            if ( DrawCard( demo.mFolder.c_str(), demo.mPreview, demo.GetTitle(), demo.GetDescription(), { cardWidth, ( kDemoPicture + 5.0f ) * unit }, kDemoPicture * unit ) ) {
                mDemo = demo.mFolder;
                mGuide = demo.ReadGuide();
            }

            ++shown;
        }

        if ( shown == 0 ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "home_no_matches" ).c_str() );
        }
    }

    auto HomeScreen::DrawDemo( const Demo &demo ) -> void {
        const auto unit{ GetUnit() };
        const ImVec2 buttonSize{ 9.0f * unit, kButtonHeight * unit };

        if ( imgui::widget::AccentButton( string::Format( "{}  {}", ICON_MD_ARROW_BACK, MKT_LOC( "world_selector_back" ) ).c_str(), buttonSize ) ) {
            mDemo.clear();
            return;
        }

        imgui::SetCursorHandOnLastItemHovered();
        ImGui::SameLine();

        if ( PrimaryButton( MKT_LOC( "home_open_demo" ), buttonSize ) ) {
            Choose( demo.mProject );
        }

        // Lines stay short enough to read.
        const auto width{ glm::min( ImGui::GetContentRegionAvail().x, kReadingWidth * unit ) };

        if ( ImGui::BeginChild( "##Guide", { width, 0.0f }, ImGuiChildFlags_AutoResizeY ) ) {
            const auto corner{ ImGui::GetCursorScreenPos() };
            const auto height{ width / kPreviewAspectRatio };
            ImGui::Dummy( { width, height } );
            DrawPreviewImage( ImGui::GetWindowDrawList(), corner, { corner.x + width, corner.y + height }, GetPicture( demo.mPreview ), kRounding * unit );

            // The guide begins with the title and what the demo shows.
            if ( !mGuide.empty() ) {
                markdown::Draw( mGuide );
            }
            else {
                PageTitle( demo.GetTitle() );
                ImGui::TextWrapped( "%s", demo.GetDescription().c_str() );
            }

            ImGui::Spacing();
            ImGui::TextDisabled( "%s", demo.mProject.GetC_Str() );
        }

        ImGui::EndChild();
    }

    // ---------------------------------------------------------------- getting started

    auto HomeScreen::DrawGettingStarted() -> void {
        const auto unit{ GetUnit() };
        PageTitle( MKT_LOC( "home_start_headline" ) );
        ImGui::TextDisabled( "%s", MKT_LOC( "home_start_text" ).c_str() );

        for ( const auto &[titleKey, textKey, folder]: kFirstSteps ) {
            const auto *demo{ mCatalog.Find( folder ) };

            if ( !demo ) {
                continue;
            }

            const auto corner{ ImGui::GetCursorScreenPos() };
            const ImVec2 size{ ImGui::GetContentRegionAvail().x, kStepHeight * unit };
            const ImVec2 end{ corner.x + size.x, corner.y + size.y };
            const auto &label{ MKT_LOC( "start_screen_open" ) };
            const ImVec2 buttonSize{ ImGui::CalcTextSize( label.c_str() ).x + kPrimaryPadding * unit * 2.0f, 2.0f * unit };
            const ImVec2 buttonAt{ end.x - unit * 1.25f - buttonSize.x, corner.y + ( size.y - buttonSize.y ) * 0.5f };
            const auto pictureEnd{ corner.x + kStepPictureWidth * unit };
            const auto textLeft{ pictureEnd + unit * 1.4f };
            const auto textWidth{ glm::max( buttonAt.x - unit - textLeft, unit ) };

            ImGui::PushID( folder );
            ImGui::Dummy( size );
            const auto next{ ImGui::GetCursorScreenPos() };

            auto &draw{ *ImGui::GetWindowDrawList() };
            draw.AddRectFilled( corner, end, ImGui::GetColorU32( ImGuiCol_Button ), kRounding * unit );
            DrawPreviewImage( &draw, corner, { pictureEnd, end.y }, GetPicture( demo->mPreview ), kRounding * unit, ImDrawFlags_RoundCornersLeft );

            const auto &text{ MKT_LOC( textKey ) };
            const auto textHeight{ ImGui::CalcTextSize( text.c_str(), nullptr, false, textWidth ).y };
            const auto top{ corner.y + ( size.y - textHeight - unit * 1.8f ) * 0.5f };
            AddText( draw, GetStrongFont(), unit * 1.15f, { textLeft, top }, textLeft + textWidth, ImGui::GetColorU32( ImGuiCol_Text ), MKT_LOC( titleKey ) );
            draw.AddText( ImGui::GetFont(), unit, { textLeft, top + unit * 1.8f }, ImGui::GetColorU32( ImGuiCol_Text, 0.7f ), text.c_str(), nullptr, textWidth );

            ImGui::SetCursorScreenPos( buttonAt );

            if ( PrimaryButton( label, buttonSize ) ) {
                Choose( demo->mProject );
            }

            ContinueAt( next );
            ImGui::PopID();
        }
    }

}// namespace mikoto::editor
