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
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>

namespace mikoto::editor {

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
        mError.clear();
        mPreviewError.clear();
        mVisible = true;
        mPopupOpened = false;
        mCloseRequested = false;
        RefreshValidation();
    }

    auto ProjectCreationDialog::Close() -> void {
        mCloseRequested = true;
    }

    auto ProjectCreationDialog::Reset() -> void {
        ReleasePreviews();
        mVisible = false;
        mPopupOpened = false;
        mCloseRequested = false;
        mReleasePreview = false;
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

    auto ProjectCreationDialog::ReleasePreviews() -> void {
        for ( auto &preview: mPreviews ) {
            preview.reset();
        }
    }

    auto ProjectCreationDialog::DrawPreview( renderer::rhi::IGpuDevice *device, asset::ModelHandle cube ) -> void {
        ImGui::SeparatorText( MKT_LOC( "project_setup_template" ).c_str() );
        ImGui::Spacing();

        // The template dropdown; each template keeps its own preview while the dialog is open.
        const auto current{ GetStarterTemplateText( mSettings.mTemplate ) };
        ImGui::SetNextItemWidth( -FLT_MIN );

        if ( ImGui::BeginCombo( "##StarterTemplate", MKT_LOC( current.mName ).c_str() ) ) {
            for ( core::usize index{}; index < kStarterTemplateCount; ++index ) {
                const auto type{ static_cast<StarterTemplate>( index ) };
                const bool selected{ type == mSettings.mTemplate };

                if ( ImGui::Selectable( MKT_LOC( GetStarterTemplateText( type ).mName ).c_str(), selected ) ) {
                    mSettings.mTemplate = type;
                    mPreviewError.clear();
                }

                if ( selected ) {
                    ImGui::SetItemDefaultFocus();
                }
            }

            ImGui::EndCombo();
        }

        const auto text{ GetStarterTemplateText( mSettings.mTemplate ) };
        ImGui::Spacing();
        const float width{ ImGui::GetContentRegionAvail().x };
        const ImVec2 size{ width, width * 9.0f / 16.0f };
        renderer::rhi::TextureHandle image{};
        if ( device && cube && mPreviewError.empty() ) {
            try {
                auto &preview{ mPreviews[static_cast<core::usize>( mSettings.mTemplate )] };
                if ( !preview ) {
                    preview = eastl::make_unique<StarterWorldPreview>();
                }
                image = preview->GetImage( device, eastl::move( cube ), mSettings.mTemplate );
            } catch ( const std::exception &error ) {
                mPreviewError = error.what();
            }
        }
        if ( image ) {
            imgui::widget::Image( image, size );
        }
        else {
            const auto origin{ ImGui::GetCursorScreenPos() };
            ImGui::GetWindowDrawList()->AddRectFilled( origin, { origin.x + size.x, origin.y + size.y },
                ImGui::GetColorU32( ImGuiCol_FrameBg ), ImGui::GetStyle().FrameRounding );
            const auto &status{ MKT_LOC( mPreviewError.empty() ? "project_setup_preview_loading" : "project_setup_preview_unavailable" ) };
            const float wrapWidth{ glm::max( 1.0f, size.x - ImGui::GetStyle().FramePadding.x * 2.0f ) };
            const auto textSize{ ImGui::CalcTextSize( status.c_str(), nullptr, false, wrapWidth ) };
            ImGui::GetWindowDrawList()->AddText( ImGui::GetFont(), ImGui::GetFontSize(),
                { origin.x + ( size.x - textSize.x ) * .5f, origin.y + ( size.y - textSize.y ) * .5f },
                ImGui::GetColorU32( ImGuiCol_TextDisabled ), status.c_str(), nullptr, wrapWidth );
            ImGui::Dummy( size );
        }
        ImGui::Spacing();
        ImGui::TextWrapped( "%s", MKT_LOC( text.mDescription ).c_str() );

        if ( text.mContents ) {
            ImGui::Spacing();
            ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
            ImGui::TextWrapped( "%s", MKT_LOC( text.mContents ).c_str() );
            ImGui::PopStyleColor();
        }
        if ( !mPreviewError.empty() ) {
            imgui::widget::TooltipText( mPreviewError );
        }
    }

    auto ProjectCreationDialog::DrawProperties( renderer::rhi::IGpuDevice *device, bool focusName ) -> void {
        const ImVec2 cellPadding{ ImGui::GetFontSize() * .5f, ImGui::GetFontSize() * .2f };
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, cellPadding );
        ImGui::SeparatorText( MKT_LOC( "project_setup_details" ).c_str() );
        ImGui::Spacing();
        bool pathChanged{};
        constexpr auto tableFlags{ ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings };
        if ( ImGui::BeginTable( "##ProjectDetails", 2, tableFlags ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch, .34f );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, .66f );
            SetupPropertyRow( "project_setup_name" );
            if ( focusName && ImGui::IsWindowAppearing() ) {
                ImGui::SetKeyboardFocusHere();
            }
            pathChanged |= ProjectInput( "##ProjectName", mSettings.mName );
            SetupPropertyRow( "project_setup_location" );
            const float browseSize{ ImGui::GetFrameHeight() };
            ImGui::SetNextItemWidth( glm::max( 1.0f, ImGui::GetContentRegionAvail().x - browseSize - ImGui::GetStyle().ItemSpacing.x ) );
            pathChanged |= ProjectInput( "##ProjectLocation", mSettings.mLocation );
            ImGui::SameLine();
            if ( ImGui::Button( ICON_MD_FOLDER_OPEN "##BrowseProjectLocation", { browseSize, browseSize } ) ) {
                const auto folder{ filesystem::OpenFolderDialog() };
                if ( !folder.IsEmpty() ) {
                    mSettings.mLocation = folder.GetPath();
                    pathChanged = true;
                }
            }
            imgui::widget::TooltipText( MKT_LOC( "project_setup_browse" ) );
            ImGui::EndTable();
        }
        if ( pathChanged ) {
            RefreshValidation();
        }
        ImGui::Spacing();
        ImGui::Indent( cellPadding.x );
        ImGui::TextDisabled( "%s", MKT_LOC( "project_setup_destination" ).c_str() );
        if ( mValidation.empty() ) {
            const auto file{ mSettings.GetProjectFile() };
            ImGui::TextWrapped( "%s", file.GetC_Str() );
        }
        else {
            ImGui::TextDisabled( "%s", MKT_LOC( "project_setup_destination_hint" ).c_str() );
        }
        ImGui::Unindent( cellPadding.x );

        ImGui::Spacing();
        ImGui::SeparatorText( MKT_LOC( "project_setup_assets" ).c_str() );
        ImGui::Spacing();
        if ( ImGui::BeginTable( "##ProjectAssets", 2, tableFlags ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthFixed, imgui::widget::GetToggleSwitchWidth() );
            SetupPropertyRow( "preferences_compress_textures" );
            imgui::widget::ToggleSwitch( "##ProjectCompressTextures", mSettings.mCompressTextures );
            SetupPropertyRow( "project_setup_compress_scene" );
            imgui::widget::ToggleSwitch( "##ProjectCompressScene", mSettings.mCompressScene );
            ImGui::EndTable();
        }

        ImGui::Spacing();
        ImGui::SeparatorText( MKT_LOC( "project_setup_rendering" ).c_str() );
        ImGui::Spacing();
        if ( ImGui::BeginTable( "##ProjectRendering", 2, tableFlags ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch, .5f );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, .5f );
            DrawRendererSetupRows( device, mSettings.mRenderer );
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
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

        if ( !ImGui::BeginCombo( id, GetAntiAliasingLabel( settings.mAntiAliasing, settings.mMultisampling ).c_str() ) ) {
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
        int resolution{ core::as<int>( settings.mResolution ) };

        if ( ImGui::Combo( "##SetupResolution", &resolution, "1280 x 720\0" "1920 x 1080\0" "2560 x 1440\0" "3840 x 2160\0" ) ) {
            settings.mResolution = core::as<renderer::rhi::RenderResolution>( resolution );
        }

        SetupPropertyRow( "renderer_anti_aliasing" );
        ( void )DrawAntiAliasingCombo( "##SetupAntiAliasing", device, settings );
    }

    auto ProjectCreationDialog::Draw( renderer::rhi::IGpuDevice *device, asset::ModelHandle cube ) -> ProjectCreationAction {
        // Defer release until the frame after the last ImGui image references
        // the renderer. GPU submissions independently retain their resources.
        if ( mReleasePreview ) {
            ReleasePreviews();
            mReleasePreview = false;
        }
        if ( !mVisible ) {
            return ProjectCreationAction::eNone;
        }
        const auto title{ imgui::widget::LocalizedLabel( "editor_layer_new_project", "NewProjectSetup" ) };
        if ( !mPopupOpened ) {
            ImGui::OpenPopup( title.c_str() );
            mPopupOpened = true;
        }
        const auto *viewport{ ImGui::GetMainViewport() };
        const float margin{ ImGui::GetFontSize() * 2.0f };
        const ImVec2 available{ glm::max( 1.0f, viewport->WorkSize.x - margin ), glm::max( 1.0f, viewport->WorkSize.y - margin ) };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Appearing, { .5f, .5f } );
        ImGui::SetNextWindowSize( { glm::min( ImGui::GetFontSize() * 58.0f, available.x ), glm::min( ImGui::GetFontSize() * 36.0f, available.y ) }, ImGuiCond_Appearing );
        ImGui::SetNextWindowSizeConstraints( { glm::min( 420.0f, available.x ), glm::min( 320.0f, available.y ) }, available );
        ProjectCreationAction action{ ProjectCreationAction::eNone };
        // Template preview plus name/location follows the familiar project browsers:
        // https://docs.unity.com/en-us/hub/project-create
        // https://dev.epicgames.com/documentation/unreal-engine/creating-a-new-project-in-unreal-engine
        bool open{ true };
        if ( ImGui::BeginPopupModal( title.c_str(), &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            if ( mCloseRequested ) {
                mVisible = false;
                mCloseRequested = false;
                mReleasePreview = true;
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                return action;
            }
            ImGui::TextWrapped( "%s", MKT_LOC( "project_setup_intro" ).c_str() );
            const float buttonHeight{ glm::max( ImGui::GetFrameHeight(), ImGui::GetFontSize() * 2.1f ) };
            const auto cancel{ string::Format( ICON_MD_CLOSE " {}###CancelNewProject", MKT_LOC( "editor_layer_cancel" ) ) };
            const auto create{ string::Format( ICON_MD_CREATE_NEW_FOLDER " {}###CreateNewProject", MKT_LOC( "project_setup_create" ) ) };
            const float cancelWidth{ glm::max( ImGui::GetFontSize() * 6.0f, ImGui::CalcTextSize( cancel.c_str(), nullptr, true ).x + ImGui::GetStyle().FramePadding.x * 2.0f ) };
            const float createWidth{ glm::max( ImGui::GetFontSize() * 9.0f, ImGui::CalcTextSize( create.c_str(), nullptr, true ).x + ImGui::GetStyle().FramePadding.x * 2.0f ) };
            const bool stackButtons{ ImGui::GetContentRegionAvail().x < cancelWidth + createWidth + ImGui::GetStyle().ItemSpacing.x };
            const float footerHeight{ buttonHeight * ( stackButtons ? 2.0f : 1.0f ) + ImGui::GetTextLineHeightWithSpacing() * 2.0f + ImGui::GetStyle().ItemSpacing.y * ( stackButtons ? 4.0f : 3.0f ) };
            const float bodyHeight{ glm::max( ImGui::GetTextLineHeight() * 3.0f, ImGui::GetContentRegionAvail().y - footerHeight ) };
            ImGui::BeginChild( "##ProjectSetupBody", { 0, bodyHeight }, ImGuiChildFlags_AlwaysUseWindowPadding );
            const bool split{ ImGui::GetContentRegionAvail().x >= ImGui::GetFontSize() * 42.0f };
            if ( split && ImGui::BeginTable( "##ProjectSetupColumns", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings ) ) {
                ImGui::TableSetupColumn( "Preview", ImGuiTableColumnFlags_WidthStretch, .48f );
                ImGui::TableSetupColumn( "Properties", ImGuiTableColumnFlags_WidthStretch, .52f );
                ImGui::TableNextColumn();
                DrawPreview( device, cube );
                ImGui::TableNextColumn();
                DrawProperties( device, split );
                ImGui::EndTable();
            }
            else if ( !split ) {
                DrawPreview( device, cube );
                DrawProperties( device, split );
            }
            ImGui::EndChild();
            ImGui::Separator();
            const auto &message{ !mError.empty() ? mError : mValidation.empty() ? MKT_LOC( "project_setup_ready" ) : MKT_LOC( mValidation.c_str() ) };
            ImGui::BeginChild( "##ProjectSetupMessage", { 0, ImGui::GetTextLineHeightWithSpacing() * 2.0f } );
            ImGui::TextWrapped( "%s", message.c_str() );
            ImGui::EndChild();
            if ( !stackButtons ) {
                ImGui::SetCursorPosX( ImGui::GetCursorPosX() + glm::max( 0.0f, ImGui::GetContentRegionAvail().x - cancelWidth - createWidth - ImGui::GetStyle().ItemSpacing.x ) );
            }
            const float availableWidth{ ImGui::GetContentRegionAvail().x };
            if ( ImGui::Button( cancel.c_str(), { stackButtons ? availableWidth : cancelWidth, buttonHeight } ) || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
                action = ProjectCreationAction::eCancel;
                mVisible = false;
                mReleasePreview = true;
                ImGui::CloseCurrentPopup();
            }
            if ( !stackButtons ) {
                ImGui::SameLine();
            }
            ImGui::BeginDisabled( !mValidation.empty() );
            if ( imgui::widget::AccentButton( create.c_str(), { stackButtons ? availableWidth : createWidth, buttonHeight } ) ) {
                // Recheck the filesystem at commit time, not on every UI frame.
                RefreshValidation();
                if ( mValidation.empty() ) {
                    action = ProjectCreationAction::eCreate;
                }
            }
            ImGui::EndDisabled();
            ImGui::EndPopup();
        }
        if ( !open ) {
            mVisible = false;
            mReleasePreview = true;
            action = ProjectCreationAction::eCancel;
        }
        return action;
    }
}
