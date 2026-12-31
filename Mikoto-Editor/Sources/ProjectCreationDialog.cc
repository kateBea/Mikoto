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
#include <string_view>

#include <glm/glm.hpp>

#include <Application/ProjectCreationDialog.hh>

#include <Text/LocalizationService.hh>
#include <Core/String.hh>
#include <Logging/Logger.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Application/GitRepository.hh>
#include <Application/GitWidgets.hh>
#include <Application/PreviewImage.hh>
#include <Application/ProjectApiDialog.hh>

namespace mikoto::editor {

    // In font sizes.
    static constexpr core::f32 kWindowWidth{ 78.0f };
    static constexpr core::f32 kWindowHeight{ 47.0f };
    static constexpr core::f32 kKindsWidth{ 13.0f };
    static constexpr core::f32 kDetailsWidth{ 23.0f };
    static constexpr core::f32 kWidthWithColumns{ 56.0f };// narrower, everything is in one column
    static constexpr core::f32 kLargestPicture{ 32.0f };
    static constexpr core::f32 kTileWidth{ 11.0f };
    static constexpr core::f32 kTileInset{ 0.35f };
    static constexpr core::f32 kTileRounding{ 0.4f };
    static constexpr core::f32 kLocationShare{ 0.6f };
    static constexpr core::f32 kSettingNameShare{ 0.48f };
    static constexpr core::f32 kFirstLowerHeight{ 14.0f };

    static constexpr core::f32 kPictureAspect{ 16.0f / 9.0f };
    static constexpr core::f32 kKindAspect{ 2.4f };
    static constexpr core::u32 kPicturesPerFrame{ 2 };

    // In pixels.
    static constexpr core::f32 kOutline{ 2.0f };
    static constexpr ImVec2 kSmallestWindow{ 420.0f, 320.0f };

    // Behind a name that lies on a picture.
    static constexpr ImU32 kShade{ IM_COL32( 0, 0, 0, 200 ) };

    auto ProjectCreationSettings::GetProjectFile() const -> filesystem::Path {
        const auto location{ filesystem::Path{ mLocation }.GetPathTyped<std::filesystem::path>() };
        const auto folder{ filesystem::Path{ mName }.GetPathTyped<std::filesystem::path>() };
        return filesystem::Path{ location / folder / ( folder.native() + std::filesystem::path{ ".mktproj" }.native() ) }.ToAbsolute();
    }

    auto ProjectCreationSettings::GetValidationError() const -> eastl::string {
        const std::string_view name{ mName.c_str() };
        if ( name.empty() || name == "." || name == ".." || name.back() == '.' || name.back() == ' ' ||
             name.find_first_of( "/\\<>:\"|?*" ) != std::string_view::npos ) {
            return "project_setup_invalid_name";
        }
        for ( const auto character: name ) {
            if ( static_cast<unsigned char>( character ) < 32 ) {
                return "project_setup_invalid_name";
            }
        }
        if ( mLocation.empty() ) {
            return "project_setup_invalid_location";
        }
        try {
            const auto parent{ filesystem::Path{ mLocation }.GetPathTyped<std::filesystem::path>() };
            const auto folder{ GetProjectFile().GetPathTyped<std::filesystem::path>().parent_path() };
            if ( std::filesystem::exists( parent ) && !std::filesystem::is_directory( parent ) ) {
                return "project_setup_invalid_location";
            }
            // Existing content is never merged or overwritten by New Project.
            if ( std::filesystem::exists( folder ) &&
                 ( !std::filesystem::is_directory( folder ) || !std::filesystem::is_empty( folder ) ) ) {
                return "project_setup_destination_exists";
            }
        } catch ( const std::filesystem::filesystem_error & ) {
            return "project_setup_location_unavailable";
        }
        return {};
    }

    static auto ResizeProjectInput( ImGuiInputTextCallbackData *data ) -> int {
        auto &value{ *static_cast<eastl::string *>( data->UserData ) };
        value.resize( core::as<core::usize>( data->BufTextLen ) );
        data->Buf = value.data();
        return 0;
    }

    static auto ProjectInput( core::cstr id, eastl::string &value ) -> bool {
        return ImGui::InputText( id, value.data(), value.capacity() + 1,
            ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_AutoSelectAll, ResizeProjectInput, &value );
    }

    auto SetupPropertyRow( core::cstr key ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped( "%s", MKT_LOC( key ).c_str() );
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth( -1.0f );
    }

    auto ProjectCreationDialog::Open( const filesystem::Path &location ) -> void {
        mSettings = {};
        mSettings.mLocation = location.GetPath();
        mTemplates = LoadProjectTemplates();
        Select( mTemplates.front() );
        mError.clear();
        mVisible = true;
        mPopupOpened = false;
        mCloseRequested = false;
        mReleasePictures = false;
        RefreshValidation();
    }

    auto ProjectCreationDialog::Close() -> void {
        mCloseRequested = true;
    }

    auto ProjectCreationDialog::Reset() -> void {
        ReleasePictures();
        mVisible = false;
        mPopupOpened = false;
        mCloseRequested = false;
        mReleasePictures = false;
    }

    auto ProjectCreationDialog::SetError( eastl::string_view message ) -> void {
        mError = message;
    }

    auto ProjectCreationDialog::IsOpen() const -> bool {
        return mVisible;
    }

    auto ProjectCreationDialog::GetSettings() const -> const ProjectCreationSettings & {
        return mSettings;
    }

    auto ProjectCreationDialog::RefreshValidation() -> void {
        mValidation = mSettings.GetValidationError();
        mError.clear();
    }

    auto ProjectCreationDialog::ReleasePictures() -> void {
        mPictures.clear();

        for ( auto &scene: mStarterScenes ) {
            scene.reset();
        }
    }

    auto ProjectCreationDialog::Select( const ProjectTemplate &chosen ) -> void {
        mSettings.mTemplate = chosen;
        mError.clear();
    }

    auto ProjectCreationDialog::SelectKind( const eastl::string &kind ) -> void {
        if ( kind == mSettings.mTemplate.mKind ) {
            return;
        }

        for ( const auto &entry: mTemplates ) {
            if ( entry.mKind == kind ) {
                Select( entry );
                return;
            }
        }
    }

    auto ProjectCreationDialog::GetPicture( renderer::rhi::IGpuDevice *device, const filesystem::Path &file ) -> renderer::rhi::TextureHandle {
        const eastl::string path{ file.GetPath() };

        if ( const auto known{ mPictures.find( path ) }; known != mPictures.end() ) {
            return known->second;
        }

        if ( mPicturesToRead == 0 ) {
            return {};
        }

        --mPicturesToRead;
        // One that is missing is remembered as such, so it is looked for only once.
        return mPictures.emplace( path, LoadPreviewTexture( device, file, "Project template" ) ).first->second;
    }

    auto ProjectCreationDialog::GetLargePicture( renderer::rhi::IGpuDevice *device, const asset::ModelHandle &cube ) -> renderer::rhi::TextureHandle {
        const auto &chosen{ mSettings.mTemplate };

        if ( chosen.IsBuiltInCode() && device && cube ) {
            auto &scene{ mStarterScenes[core::as<core::usize>( chosen.mStarterScene )] };

            try {
                if ( !scene ) {
                    scene = eastl::make_unique<StarterWorldPreview>();
                }

                if ( auto image{ scene->GetImage( device, cube, chosen.mStarterScene ) } ) {
                    return image;
                }
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_WARN( "Cannot render the template's scene: {}", error.what() );
            }
        }

        return GetPicture( device, chosen.mPicture );
    }

    // A picture that can be chosen, with its name on it or below it. Returns whether it was pressed.
    static auto DrawPictureButton( const eastl::string &name, const renderer::rhi::TextureHandle &picture, const ImVec2 &size, const bool isNameBelow, const bool isSelected ) -> bool {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto rounding{ fontSize * kTileRounding };
        const auto inset{ fontSize * kTileInset };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 maximum{ minimum.x + size.x, minimum.y + size.y };

        const bool isPressed{ ImGui::InvisibleButton( "##Picture", size, ImGuiButtonFlags_EnableNav ) };
        const bool isHovered{ ImGui::IsItemHovered() };
        imgui::SetCursorHandOnLastItemHovered();

        auto *draw{ ImGui::GetWindowDrawList() };
        const ImVec2 textSize{ ImGui::CalcTextSize( name.c_str() ) };

        if ( isNameBelow ) {
            draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( isHovered ? ImGuiCol_ButtonHovered : ImGuiCol_Button ), rounding );
            const ImVec2 pictureMaximum{ maximum.x - inset, maximum.y - textSize.y - inset * 2.0f };
            DrawPreviewImage( draw, { minimum.x + inset, minimum.y + inset }, pictureMaximum, picture, rounding * 0.5f );
            draw->PushClipRect( minimum, { maximum.x - inset, maximum.y }, true );
            draw->AddText( { eastl::max( minimum.x + inset, ( minimum.x + maximum.x - textSize.x ) * 0.5f ), pictureMaximum.y + inset * 0.5f }, ImGui::GetColorU32( ImGuiCol_Text ), name.c_str() );
            draw->PopClipRect();
        }
        else {
            DrawPreviewImage( draw, minimum, maximum, picture, rounding );
            const auto shadeTop{ maximum.y - textSize.y * 2.2f };
            DrawPreviewShade( draw, { minimum.x, shadeTop }, maximum, kShade, rounding );
            draw->PushClipRect( minimum, { maximum.x - inset, maximum.y }, true );
            draw->AddText( { minimum.x + inset * 2.0f, maximum.y - textSize.y - inset }, IM_COL32_WHITE, name.c_str() );
            draw->PopClipRect();
        }

        if ( isSelected || isHovered ) {
            draw->AddRect( minimum, maximum, isSelected ? imgui::GetColorU32( imgui::ThemeColor::eAccent ) : ImGui::GetColorU32( ImGuiCol_Border ), rounding, ImDrawFlags_None, kOutline );
        }

        return isPressed;
    }

    auto ProjectCreationDialog::DrawKinds( renderer::rhi::IGpuDevice *device ) -> void {
        // Whole pixels: otherwise the picture shows below its shade as a thin line.
        const ImVec2 size{ glm::floor( ImGui::GetContentRegionAvail().x ), glm::floor( ImGui::GetContentRegionAvail().x / kKindAspect ) };
        const eastl::string *last{};

        for ( const auto &entry: mTemplates ) {
            if ( last && *last == entry.mKind ) {
                continue;
            }

            last = &entry.mKind;
            ImGui::PushID( entry.mKind.c_str() );

            // Its first template stands for the kind.
            if ( DrawPictureButton( GetTemplateKindName( entry.mKind ), GetPicture( device, entry.mPicture ), size, false, entry.mKind == mSettings.mTemplate.mKind ) ) {
                SelectKind( entry.mKind );
            }

            ImGui::PopID();
        }
    }

    auto ProjectCreationDialog::DrawKindList() -> void {
        ImGui::SetNextItemWidth( -FLT_MIN );

        if ( !ImGui::BeginCombo( "##TemplateKind", GetTemplateKindName( mSettings.mTemplate.mKind ).c_str() ) ) {
            return;
        }

        const eastl::string *last{};

        for ( const auto &entry: mTemplates ) {
            if ( last && *last == entry.mKind ) {
                continue;
            }

            last = &entry.mKind;

            if ( ImGui::Selectable( GetTemplateKindName( entry.mKind ).c_str(), entry.mKind == mSettings.mTemplate.mKind ) ) {
                SelectKind( entry.mKind );
            }
        }

        ImGui::EndCombo();
    }

    auto ProjectCreationDialog::DrawTemplates( renderer::rhi::IGpuDevice *device ) -> bool {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto gap{ ImGui::GetStyle().ItemSpacing.x };
        const auto available{ eastl::max( 1.0f, ImGui::GetContentRegionAvail().x ) };
        const auto columns{ eastl::max( 1, core::as<core::i32>( ( available + gap ) / ( fontSize * kTileWidth + gap ) ) ) };
        const auto width{ ( available + gap ) / core::as<core::f32>( columns ) - gap };
        const ImVec2 size{ width, ( width - fontSize * kTileInset * 2.0f ) / kPictureAspect + ImGui::GetTextLineHeight() + fontSize * kTileInset * 3.0f };

        const auto kind{ mSettings.mTemplate.mKind };
        core::i32 place{};
        bool isTaken{};

        for ( const auto &entry: mTemplates ) {
            if ( entry.mKind != kind ) {
                continue;
            }

            if ( place % columns != 0 ) {
                ImGui::SameLine();
            }

            ImGui::PushID( place );

            if ( DrawPictureButton( entry.mName, GetPicture( device, entry.mPicture ), size, true, entry.mName == mSettings.mTemplate.mName ) ) {
                Select( entry );
            }

            isTaken |= ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left );
            ImGui::PopID();
            ++place;
        }

        return isTaken;
    }

    auto ProjectCreationDialog::DrawDetails( renderer::rhi::IGpuDevice *device, const asset::ModelHandle &cube ) -> void {
        const auto &chosen{ mSettings.mTemplate };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const auto width{ glm::min( ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * kLargestPicture ) };
        const ImVec2 size{ width, width / kPictureAspect };
        ImGui::Dummy( size );
        DrawPreviewImage( ImGui::GetWindowDrawList(), minimum, { minimum.x + size.x, minimum.y + size.y }, GetLargePicture( device, cube ), ImGui::GetFontSize() * kTileRounding );

        ImGui::Spacing();
        imgui::widget::StrongText( chosen.mName.c_str() );
        ImGui::TextWrapped( "%s", chosen.mDescription.c_str() );

        if ( !chosen.mContents.empty() ) {
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
            ImGui::TextWrapped( "%s", chosen.mContents.c_str() );
            ImGui::PopStyleColor();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        if ( ImGui::BeginTable( "##ProjectSettings", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings ) ) {
            ImGui::TableSetupColumn( "Name", ImGuiTableColumnFlags_WidthStretch, kSettingNameShare );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, 1.0f - kSettingNameShare );
            SetupPropertyRow( "project_setup_graphics_api" );
            ( void )DrawProjectApiList( "##ProjectGraphicsApi", mSettings.mGraphicsApi );
            imgui::widget::TooltipText( MKT_LOC( "project_api_help" ) );
            DrawRendererSetupRows( device, mSettings.mRenderer );
            SetupPropertyRow( "preferences_compress_textures" );
            imgui::widget::ToggleSwitch( "##ProjectCompressTextures", mSettings.mCompressTextures );
            SetupPropertyRow( "project_setup_compress_scene" );
            imgui::widget::ToggleSwitch( "##ProjectCompressScene", mSettings.mCompressScene );
            ImGui::EndTable();
        }

        if ( HasSimplerPicture( mSettings.mGraphicsApi ) ) {
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
            ImGui::TextWrapped( "%s", MKT_LOC( "project_api_simpler_picture" ).c_str() );
            ImGui::PopStyleColor();
        }
    }

    auto ProjectCreationDialog::DrawDestination() -> void {
        const auto drawField{ [this]( const core::cstr key, const core::cstr id, eastl::string &value, const float end ) -> void {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( key ).c_str() );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( glm::max( 1.0f, end - ImGui::GetCursorPosX() ) );

            if ( ProjectInput( id, value ) ) {
                RefreshValidation();
            }
        } };

        const auto spacing{ ImGui::GetStyle().ItemSpacing.x };
        const auto browseSize{ ImGui::GetFrameHeight() };
        const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
        const bool isOneRow{ ImGui::GetContentRegionAvail().x >= ImGui::GetFontSize() * kWidthWithColumns };

        drawField( "project_setup_name", "##ProjectName", mSettings.mName, isOneRow ? end * ( 1.0f - kLocationShare ) - spacing : end );

        if ( isOneRow ) {
            ImGui::SameLine( 0.0f, spacing * 2.0f );
        }

        drawField( "project_setup_location", "##ProjectLocation", mSettings.mLocation, end - browseSize - spacing );
        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##BrowseProjectLocation", ICON_MD_FOLDER_OPEN, { browseSize, browseSize } ) ) {
            if ( const auto folder{ filesystem::OpenFolderDialog() }; !folder.IsEmpty() ) {
                mSettings.mLocation = folder.GetPath();
                RefreshValidation();
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "project_setup_browse" ) );
    }

    // Whether the project is a Git repository, and what that has; or that there is no git.
    auto ProjectCreationDialog::DrawRepository( GitRepository &git ) -> void {
        const auto *installation{ git.GetInstallation() };

        if ( installation && !installation->mHasGit ) {
            DrawGitMissing( git );
            return;
        }

        ( void )DrawGitTick( "##Repository", "git_make_repository", mSettings.mIsRepository, true );
        ImGui::SameLine();
        ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
        imgui::widget::FittedText( MKT_LOC( "git_repository_help" ).c_str() );
        ImGui::PopStyleColor();

        const auto inset{ GetGitTickInset() };
        ImGui::Indent( inset );
        ImGui::BeginDisabled( !mSettings.mIsRepository );
        DrawGitCreation( git, mSettings.mRepository );
        ImGui::EndDisabled();
        ImGui::Unindent( inset );
    }

    // Where the project goes, and what makes it.
    auto ProjectCreationDialog::DrawLowerPart( GitRepository &git ) -> ProjectCreationAction {
        const auto top{ ImGui::GetCursorPosY() };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetFieldPadding() };

        ImGui::Separator();
        ImGui::Spacing();
        DrawDestination();
        ImGui::Spacing();
        DrawRepository( git );
        ImGui::Spacing();
        const auto action{ DrawFooter() };

        mLowerHeight = ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y - top;
        return action;
    }

    auto ProjectCreationDialog::DrawFooter() -> ProjectCreationAction {
        auto action{ ProjectCreationAction::eNone };
        const auto &style{ ImGui::GetStyle() };
        const auto cancel{ imgui::widget::LocalizedLabel( "editor_layer_cancel", "CancelNewProject" ) };
        const auto create{ imgui::widget::LocalizedLabel( "project_setup_create", "CreateNewProject" ) };
        const auto getWidth{ [&style]( const eastl::string &label ) -> float {
            return glm::max( ImGui::GetFontSize() * 7.0f, ImGui::CalcTextSize( label.c_str(), nullptr, true ).x + style.FramePadding.x * 4.0f );
        } };
        const float cancelWidth{ getWidth( cancel ) };
        const float createWidth{ getWidth( create ) };
        const float buttonsStart{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - cancelWidth - createWidth - style.ItemSpacing.x };

        // Where the project will be, or why it can't be there.
        const bool isWrong{ !mError.empty() || !mValidation.empty() };
        const filesystem::Path folder{ mSettings.GetProjectFile().GetPathTyped<std::filesystem::path>().parent_path() };
        const auto message{ !mError.empty() ? mError : !mValidation.empty() ? MKT_LOC( mValidation.c_str() ) :
            string::Format( fmt::runtime( MKT_LOC( "project_setup_creates" ).c_str() ), folder.GetC_Str() ) };
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor( ImGuiCol_Text, isWrong ? imgui::GetColor( imgui::ThemeColor::eWarning ) : imgui::widget::GetQuietTextColor() );
        ImGui::PushClipRect( ImGui::GetCursorScreenPos(), { ImGui::GetWindowPos().x + buttonsStart - style.ItemSpacing.x, ImGui::GetCursorScreenPos().y + ImGui::GetFrameHeight() }, true );
        ImGui::TextUnformatted( message.c_str() );
        ImGui::PopClipRect();
        ImGui::PopStyleColor();
        imgui::widget::TooltipText( message );

        ImGui::SameLine();
        ImGui::SetCursorPosX( glm::max( style.WindowPadding.x, buttonsStart ) );

        if ( ImGui::Button( cancel.c_str(), { cancelWidth, 0.0f } ) || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            action = ProjectCreationAction::eCancel;
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !mValidation.empty() );

        if ( imgui::widget::AccentButton( create.c_str(), { createWidth, 0.0f } ) ) {
            action = ProjectCreationAction::eCreate;
        }

        ImGui::EndDisabled();
        return action;
    }

    static auto GetAntiAliasingLabel( const renderer::AntiAliasing method, const renderer::rhi::Multisampling samples ) -> eastl::string {
        switch ( method ) {
            case renderer::AntiAliasing::eMsaa:
                return string::Format( "MSAA {}x", 1u << core::as<core::u32>( samples ) );
            case renderer::AntiAliasing::eTemporal:
                return MKT_LOC( "renderer_anti_aliasing_temporal" );
            case renderer::AntiAliasing::eDlaa:
                return "DLAA";
            case renderer::AntiAliasing::eSmaa:
                return "SMAA";
            default:
                return MKT_LOC( "renderer_anti_aliasing_none" );
        }
    }

    auto DrawAntiAliasingCombo( const core::cstr id, renderer::rhi::IGpuDevice *device, renderer::SceneRenderSettings &settings ) -> bool {
        bool changed{};

        if ( !imgui::widget::BeginDropdown( id, GetAntiAliasingLabel( settings.mAntiAliasing, settings.mMultisampling ).c_str() ) ) {
            return changed;
        }

        for ( const auto method: { renderer::AntiAliasing::eNone, renderer::AntiAliasing::eTemporal, renderer::AntiAliasing::eDlaa, renderer::AntiAliasing::eSmaa } ) {
            // TAA stands in where the network doesn't run, so a project that has it keeps it.
            const bool isMissing{ method == renderer::AntiAliasing::eDlaa && device && renderer::GetDlaaSupport( *device ) == renderer::rhi::DenoiserSupport::eUnavailable };
            ImGui::BeginDisabled( isMissing && settings.mAntiAliasing != method );

            if ( ImGui::Selectable( GetAntiAliasingLabel( method, settings.mMultisampling ).c_str(), settings.mAntiAliasing == method ) ) {
                settings.mAntiAliasing = method;
                changed = true;
            }

            ImGui::EndDisabled();

            if ( isMissing ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_dlaa_missing" ).c_str() );
            }
        }

        for ( auto index{ core::as<core::u32>( renderer::rhi::Multisampling::eMsaaX2 ) }; index <= core::as<core::u32>( renderer::rhi::Multisampling::eMsaaX16 ); ++index ) {
            const auto samples{ core::as<renderer::rhi::Multisampling>( index ) };

            if ( !device || !device->SupportsSceneMultisampling( samples ) ) {
                continue;
            }

            const bool selected{ settings.mAntiAliasing == renderer::AntiAliasing::eMsaa && settings.mMultisampling == samples };

            if ( ImGui::Selectable( GetAntiAliasingLabel( renderer::AntiAliasing::eMsaa, samples ).c_str(), selected ) ) {
                settings.mAntiAliasing = renderer::AntiAliasing::eMsaa;
                settings.mMultisampling = samples;
                changed = true;
            }
        }

        ImGui::EndCombo();
        return changed;
    }

    auto DrawRendererSetupRows( renderer::rhi::IGpuDevice *device, renderer::SceneRenderSettings &settings ) -> void {
        SetupPropertyRow( "project_setup_resolution" );

        // In the order of RenderResolution.
        static constexpr eastl::array<core::cstr, 4> kResolutions{ "1280 x 720", "1920 x 1080", "2560 x 1440", "3840 x 2160" };

        if ( imgui::widget::BeginDropdown( "##SetupResolution", kResolutions[core::as<core::usize>( settings.mResolution )] ) ) {
            for ( core::usize index{}; index < kResolutions.size(); ++index ) {
                const auto resolution{ core::as<renderer::rhi::RenderResolution>( index ) };

                if ( ImGui::Selectable( kResolutions[index], settings.mResolution == resolution ) ) {
                    settings.mResolution = resolution;
                }
            }

            ImGui::EndCombo();
        }

        SetupPropertyRow( "renderer_anti_aliasing" );
        ( void )DrawAntiAliasingCombo( "##SetupAntiAliasing", device, settings );
    }

    auto ProjectCreationDialog::Draw( renderer::rhi::IGpuDevice *device, asset::ModelHandle cube, GitRepository &git ) -> ProjectCreationAction {
        // Let go of the pictures one frame after ImGui has drawn them for the last time.
        if ( mReleasePictures ) {
            ReleasePictures();
            mReleasePictures = false;
        }

        if ( !mVisible ) {
            return ProjectCreationAction::eNone;
        }

        mPicturesToRead = kPicturesPerFrame;
        const auto title{ imgui::widget::LocalizedLabel( "editor_layer_new_project", "NewProjectSetup" ) };

        if ( !mPopupOpened ) {
            ImGui::OpenPopup( title.c_str() );
            mPopupOpened = true;
        }

        const auto *viewport{ ImGui::GetMainViewport() };
        const float fontSize{ ImGui::GetFontSize() };
        const float margin{ fontSize * 2.0f };
        const ImVec2 available{ glm::max( 1.0f, viewport->WorkSize.x - margin ), glm::max( 1.0f, viewport->WorkSize.y - margin ) };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Appearing, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSize( { glm::min( fontSize * kWindowWidth, available.x ), glm::min( fontSize * kWindowHeight, available.y ) }, ImGuiCond_Appearing );
        ImGui::SetNextWindowSizeConstraints( { glm::min( kSmallestWindow.x, available.x ), glm::min( kSmallestWindow.y, available.y ) }, available );

        auto action{ ProjectCreationAction::eNone };
        bool isOpen{ true };

        // Kinds, their templates and what the chosen one has, as in the project browsers people know:
        // https://dev.epicgames.com/documentation/unreal-engine/creating-a-new-project-in-unreal-engine
        // https://docs.unity.com/en-us/hub/project-create
        if ( ImGui::BeginPopupModal( title.c_str(), &isOpen, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            const auto &style{ ImGui::GetStyle() };
            const bool hasColumns{ ImGui::GetContentRegionAvail().x >= fontSize * kWidthWithColumns };
            const float lowerHeight{ mLowerHeight > 0.0f ? mLowerHeight : fontSize * kFirstLowerHeight };
            const float bodyHeight{ glm::max( fontSize, ImGui::GetContentRegionAvail().y - lowerHeight - style.ItemSpacing.y ) };
            bool isTaken{};

            if ( hasColumns ) {
                const float middle{ ImGui::GetContentRegionAvail().x - fontSize * ( kKindsWidth + kDetailsWidth ) - style.ItemSpacing.x * 2.0f };

                if ( ImGui::BeginChild( "##TemplateKinds", { fontSize * kKindsWidth, bodyHeight } ) ) {
                    DrawKinds( device );
                }

                ImGui::EndChild();
                ImGui::SameLine();

                if ( ImGui::BeginChild( "##Templates", { middle, bodyHeight }, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders ) ) {
                    isTaken = DrawTemplates( device );
                }

                ImGui::EndChild();
                ImGui::SameLine();

                if ( ImGui::BeginChild( "##TemplateDetails", { 0.0f, bodyHeight } ) ) {
                    DrawDetails( device, cube );
                }

                ImGui::EndChild();
            }
            else {
                if ( ImGui::BeginChild( "##TemplateColumn", { 0.0f, bodyHeight } ) ) {
                    DrawKindList();
                    isTaken = DrawTemplates( device );
                    ImGui::Spacing();
                    DrawDetails( device, cube );
                }

                ImGui::EndChild();
            }

            action = DrawLowerPart( git );

            if ( isTaken && action == ProjectCreationAction::eNone ) {
                action = ProjectCreationAction::eCreate;
            }

            // The folder may have changed since the name was typed.
            if ( action == ProjectCreationAction::eCreate ) {
                RefreshValidation();
                action = mValidation.empty() ? action : ProjectCreationAction::eNone;
            }

            if ( mCloseRequested || action == ProjectCreationAction::eCancel ) {
                mCloseRequested = false;
                isOpen = false;
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }

        if ( !isOpen ) {
            mVisible = false;
            mReleasePictures = true;
            action = ProjectCreationAction::eCancel;
        }

        return action;
    }
}
