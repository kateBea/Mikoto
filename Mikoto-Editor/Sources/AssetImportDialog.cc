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

#include <algorithm>

#include <imgui.h>

#include <Application/AssetImportDialog.hh>

#include <Assets/Utility.hh>
#include <Text/LocalizationService.hh>
#include <Core/String.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>

namespace mikoto::editor {

    MKT_NODISCARD static auto GetImportButtonHeight() -> float {
        return std::max( ImGui::GetFrameHeight(), ImGui::GetFontSize() * 2.1f );
    }

    static auto DrawImportSources( EditorUploadContext &upload ) -> void {
        ImGui::SeparatorText( MKT_LOC( "asset_import_sources" ).c_str() );

        const float spacing{ ImGui::GetStyle().ItemSpacing.y };
        const float lineHeight{ ImGui::GetTextLineHeightWithSpacing() };
        const float detailsHeight{ ImGui::GetTextLineHeight() + ImGui::GetFrameHeight() + spacing * 2.0f };
        const float listHeight{ std::max( lineHeight * 2.0f,
            ImGui::GetContentRegionAvail().y - detailsHeight ) };

        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { ImGui::GetFontSize() * .5f, ImGui::GetFontSize() * .3f } );

        if ( ImGui::BeginTable( "##ImportSources", 2,
                 ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY |
                     ImGuiTableFlags_PadOuterX | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings,
                 { 0.0f, listHeight } ) ) {
            ImGui::TableSetupColumn( MKT_LOC( "asset_import_file" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( MKT_LOC( "asset_import_type" ).c_str(), ImGuiTableColumnFlags_WidthFixed,
                ImGui::GetFontSize() * 5.0f );
            ImGui::TableSetupScrollFreeze( 0, 1 );
            ImGui::TableHeadersRow();

            ImGuiListClipper clipper{};
            clipper.Begin( static_cast<int>( upload.mDroppedPaths.size() ) );

            while ( clipper.Step() ) {
                for ( int index{ clipper.DisplayStart }; index < clipper.DisplayEnd; ++index ) {
                    const auto &path{ upload.mDroppedPaths[index] };
                    const auto filename{ path.GetFilename() };
                    // Stable row IDs also distinguish identical filenames from different folders.
                    const auto label{ string::Format( "{}###Source", filename ) };
                    ImGui::PushID( index );
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();

                    if ( ImGui::Selectable( label.c_str(), upload.mSelectedPath == core::as<core::usize>( index ),
                             ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_NoAutoClosePopups ) ) {
                        upload.mSelectedPath = core::as<core::usize>( index );
                    }

                    imgui::widget::TooltipText( path.GetPath() );
                    ImGui::TableNextColumn();
                    const char *type{ asset::IsFileModel( path ) ? "asset_import_model" :
                        asset::IsFileImage( path ) ? "asset_import_texture" :
                        asset::IsFileAudio( path ) ? "asset_import_audio" : "asset_import_unsupported" };
                    ImGui::TextDisabled( "%s", MKT_LOC( type ).c_str() );
                    ImGui::PopID();
                }
            }

            ImGui::EndTable();
        }

        ImGui::PopStyleVar();

        ImGui::TextDisabled( "%s", MKT_LOC( "asset_import_source_path" ).c_str() );

        eastl::string selectedPath{};

        if ( !upload.mDroppedPaths.empty() ) {
            upload.mSelectedPath = std::min( upload.mSelectedPath, upload.mDroppedPaths.size() - 1 );
            selectedPath = upload.mDroppedPaths[upload.mSelectedPath].GetC_Str();
        }

        ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x );
        ImGui::InputText( "##ImportSourcePath", selectedPath.data(), selectedPath.size() + 1,
            ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );
        imgui::widget::TooltipText( selectedPath );
    }

    static auto DrawImportOption( const char *key, bool &value ) -> void {
        ImGui::PushID( key );
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped( "%s", MKT_LOC( key ).c_str() );
        ImGui::TableNextColumn();
        imgui::widget::ToggleSwitch( "##Enabled", value );
        ImGui::PopID();
    }

    static auto DrawModelImportOptions( asset::ImportConfiguration &settings ) -> void {
        // Keep the Stats row styling, with a stretching label column so both
        // groups pin their checkboxes to the settings pane's right edge.
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { ImGui::GetFontSize() * .4f, ImGui::GetFontSize() * .1f } );
        ImGui::SeparatorText( MKT_LOC( "asset_import_model_contents" ).c_str() );

        if ( ImGui::BeginTable( "##ModelContents", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_NoSavedSettings, { 0.0f, 0.0f } ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthFixed, imgui::widget::GetToggleSwitchWidth() );
            
            DrawImportOption( "asset_import_meshes", settings.mImportMesh );

            ImGui::BeginDisabled( !settings.mImportMesh );

            DrawImportOption( "asset_import_combine_meshes", settings.mCombineMeshes );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "asset_import_combine_meshes_help" ).c_str() );

            DrawImportOption( "asset_import_virtual_geometry", settings.mVirtualGeometry );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "asset_import_virtual_geometry_help" ).c_str() );

            DrawImportOption( "asset_import_impostor", settings.mImpostor.mBakesOnImport );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "asset_import_impostor_help" ).c_str() );

            ImGui::EndDisabled();
            DrawImportOption( "asset_import_cameras", settings.mImportCameras );
            DrawImportOption( "asset_import_skeletons", settings.mImportSkeletons );
            
            ImGui::BeginDisabled( !settings.mImportSkeletons );
            
            DrawImportOption( "asset_import_animations", settings.mImportAnimations );
            
            ImGui::EndDisabled();
            
            DrawImportOption( "asset_import_materials", settings.mImportMaterials );
            
            ImGui::BeginDisabled( !settings.mImportMaterials );
            
            DrawImportOption( "asset_import_textures", settings.mImportTextures );
            
            ImGui::EndDisabled();
            ImGui::EndTable();
        }

        ImGui::SeparatorText( MKT_LOC( "asset_import_transforms" ).c_str() );

        if ( settings.mImportSkeletons ) {
            settings.mImportTranslation = true;
            settings.mImportRotation = true;
            settings.mImportScale = true;
            
            ImGui::TextWrapped( "%s", MKT_LOC( "asset_import_skeleton_transforms" ).c_str() );
        }

        ImGui::BeginDisabled( settings.mImportSkeletons );

        if ( ImGui::BeginTable( "##ModelTransforms", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_NoSavedSettings, { 0.0f, 0.0f } ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthFixed, imgui::widget::GetToggleSwitchWidth() );
            
            DrawImportOption( "asset_import_translation", settings.mImportTranslation );
            DrawImportOption( "asset_import_rotation", settings.mImportRotation );
            DrawImportOption( "asset_import_scale", settings.mImportScale );
            
            ImGui::EndTable();
        }

        ImGui::EndDisabled();
        ImGui::PopStyleVar();
    }

    auto DrawProjectLocalImportOption( bool &enabled ) -> void {
        ImGui::SeparatorText( MKT_LOC( "asset_import_other_options" ).c_str() );
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { ImGui::GetFontSize() * .4f, ImGui::GetFontSize() * .1f } );
        if ( ImGui::BeginTable( "##OtherImportOptions", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_NoSavedSettings ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthFixed, imgui::widget::GetToggleSwitchWidth() );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextWrapped( "%s", MKT_LOC( "asset_import_project_local" ).c_str() );
            ImGui::SameLine();
            ImGui::TextDisabled( "(?)" );
            imgui::widget::TooltipText( MKT_LOC( "asset_import_project_local_help" ) );
            ImGui::TableNextColumn();
            imgui::widget::ToggleSwitch( "##MakeProjectLocal", enabled );
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
    }

    auto DrawAssetImportContents( EditorUploadContext &upload, bool hasScene ) -> AssetImportDialogAction {
        core::usize modelCount{};
        core::usize textureCount{};
        bool hasUnsupportedSources{};
        core::usize audioCount{};

        for ( const auto &path: upload.mDroppedPaths ) {
            const bool model{ asset::IsFileModel( path ) };
            const bool texture{ asset::IsFileImage( path ) };
            modelCount += model ? 1 : 0;
            textureCount += texture ? 1 : 0;
            audioCount += asset::IsFileAudio( path ) ? 1 : 0;
            hasUnsupportedSources |= !model && !texture && !asset::IsFileAudio( path );
        }

        ImGui::TextUnformatted( MKT_LOC( "asset_import_review" ).c_str() );
        const auto summary{ string::Format( fmt::runtime( MKT_LOC( "asset_import_summary" ).c_str() ), modelCount, textureCount ) };
        ImGui::TextDisabled( "%s", summary.c_str() );
        if ( audioCount > 0 ) {
            ImGui::TextDisabled( "%s: %zu", MKT_LOC( "asset_import_audio" ).c_str(), audioCount );
        }
        const float buttonHeight{ GetImportButtonHeight() };
        const auto importText{ string::Format( fmt::runtime( MKT_LOC( "asset_import_import_count" ).c_str() ), upload.mDroppedPaths.size() ) };
        const auto importLabel{ string::Format( ICON_MD_FILE_DOWNLOAD " {}###ImportAssets", importText ) };
        const auto cancelLabel{ string::Format( ICON_MD_CLOSE " {}###CancelImport", MKT_LOC( "editor_layer_cancel" ) ) };
        const auto removeLabel{ string::Format( ICON_MD_REMOVE_CIRCLE_OUTLINE " {}###RemoveImportSource", MKT_LOC( "asset_import_remove" ) ) };
        const auto resetLabel{ string::Format( ICON_MD_RESTORE " {}###ResetImportSettings", MKT_LOC( "asset_import_reset" ) ) };
        const float cancelWidth{ std::max( ImGui::GetFontSize() * 6.0f, ImGui::CalcTextSize( cancelLabel.c_str(), nullptr, true ).x + ImGui::GetStyle().FramePadding.x * 2.0f ) };
        const float importWidth{ std::max( ImGui::GetFontSize() * 8.0f, ImGui::CalcTextSize( importLabel.c_str(), nullptr, true ).x + ImGui::GetStyle().FramePadding.x * 2.0f ) };
        const float removeWidth{ ImGui::CalcTextSize( removeLabel.c_str(), nullptr, true ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
        const float resetWidth{ ImGui::CalcTextSize( resetLabel.c_str(), nullptr, true ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
        const float optionsWidth{ removeWidth + ( modelCount > 0 ? resetWidth + ImGui::GetStyle().ItemSpacing.x : 0.0f ) };
        const bool wrapFooterButtons{ optionsWidth + cancelWidth + importWidth + ImGui::GetStyle().ItemSpacing.x * 2.0f > ImGui::GetContentRegionAvail().x };
        const float footerButtonsHeight{ buttonHeight + ( wrapFooterButtons ? buttonHeight + ImGui::GetStyle().ItemSpacing.y : 0.0f ) };
        const bool hasMessage{ !upload.mError.empty() || upload.mDroppedPaths.empty() || !hasScene || hasUnsupportedSources ||
            ( modelCount > 0 && !upload.mSettings.mImportMesh && !upload.mSettings.mImportSkeletons && !upload.mSettings.mImportCameras ) };
        const float messageHeight{ hasMessage ? ImGui::GetTextLineHeightWithSpacing() * 2.0f : 0.0f };
        
        // Reserve messages only when needed. The body absorbs their height so
        // the action row stays anchored without an empty strip above it.
        const float footerHeight{ footerButtonsHeight + ImGui::GetStyle().ItemSpacing.y * 3.0f + ImGui::GetStyle().CellPadding.y * 2.0f + ( hasMessage ? messageHeight + ImGui::GetStyle().ItemSpacing.y : 0.0f ) };
        const float bodyHeight{ std::max( ImGui::GetFontSize() * 6.0f, ImGui::GetContentRegionAvail().y - footerHeight ) };

        // A bounded body and independently scrolling panes keep the footer stable
        // for long paths, large batches and small windows. The source-list/settings
        // split follows UE's Interchange review flow, without parsing models on the UI thread.
        // https://dev.epicgames.com/documentation/en-us/unreal-engine/importing-assets-using-interchange-in-unreal-engine#interchangepreview
        if ( ImGui::BeginTable( "##ImportLayout", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerV |
                 ImGuiTableFlags_NoSavedSettings, { 0.0f, bodyHeight } ) ) {
            ImGui::TableSetupColumn( "Sources", ImGuiTableColumnFlags_WidthStretch, 0.48f );
            ImGui::TableSetupColumn( "Settings", ImGuiTableColumnFlags_WidthStretch, 0.52f );
            
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            
            ImGui::BeginChild( "##SourcePane", { 0.0f, bodyHeight }, ImGuiChildFlags_None );
            
            DrawImportSources( upload );
            
            ImGui::EndChild();
            
            ImGui::TableNextColumn();
            
            ImGui::BeginChild( "##SettingsPane", { 0.0f, bodyHeight }, ImGuiChildFlags_None );
            ImGui::SeparatorText( MKT_LOC( "asset_import_settings" ).c_str() );

            if ( modelCount > 0 ) {
                ImGui::TextWrapped( "%s", MKT_LOC( "asset_import_batch_settings" ).c_str() );
                DrawModelImportOptions( upload.mSettings );
            }

            if ( textureCount > 0 ) {
                ImGui::TextWrapped( "%s", MKT_LOC( "asset_import_texture_help" ).c_str() );
            }

            DrawProjectLocalImportOption( upload.mMakeProjectLocal );

            ImGui::EndChild();
            ImGui::EndTable();
        }

        // Evaluate validation after the settings controls have been drawn.
        bool hasModels{};
        bool hasUnsupported{};

        for ( const auto &path: upload.mDroppedPaths ) {
            const bool model{ asset::IsFileModel( path ) };
            hasModels |= model;
            hasUnsupported |= !model && !asset::IsFileImage( path ) && !asset::IsFileAudio( path );
        }

        const char *validation{ upload.mDroppedPaths.empty() ? "asset_import_empty" :
            !hasScene ? "asset_import_no_scene" :
            hasUnsupported ? "asset_import_unsupported_help" :
            hasModels && !upload.mSettings.mImportMesh && !upload.mSettings.mImportSkeletons && !upload.mSettings.mImportCameras ? "asset_import_no_content" : nullptr };
        
        ImGui::Separator();

        if ( hasMessage ) {
            ImGui::BeginChild( "##ImportMessage", { 0.0f, messageHeight }, ImGuiChildFlags_None );

            if ( !upload.mError.empty() ) {
                ImGui::TextWrapped( "%s", upload.mError.c_str() );
            }
            else if ( validation ) {
                ImGui::TextWrapped( "%s", MKT_LOC( validation ).c_str() );
            }

            ImGui::EndChild();
        }

        if ( hasModels ) {
            if ( ImGui::Button( resetLabel.c_str(), { resetWidth, buttonHeight } ) ) {
                upload.mSettings = {};
                upload.mMakeProjectLocal = false;
            }

            ImGui::SameLine();
        }

        ImGui::BeginDisabled( upload.mDroppedPaths.empty() );
        const bool removeSelected{ imgui::widget::DangerButton( removeLabel.c_str(), { removeWidth, buttonHeight } ) };
        imgui::widget::TooltipText( MKT_LOC( "asset_import_remove_help" ) );
        ImGui::EndDisabled();

        if ( !wrapFooterButtons ) {
            ImGui::SameLine();
        }

        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + std::max( 0.0f,
            ImGui::GetContentRegionAvail().x - cancelWidth - importWidth - ImGui::GetStyle().ItemSpacing.x ) );
        AssetImportDialogAction action{ AssetImportDialogAction::eNone };

        if ( ImGui::Button( cancelLabel.c_str(), { cancelWidth, buttonHeight } ) ||
             ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            action = AssetImportDialogAction::eCancel;
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( validation != nullptr );

        if ( imgui::widget::AccentButton( importLabel.c_str(), { importWidth, buttonHeight } ) ) {
            action = AssetImportDialogAction::eImport;
        }

        ImGui::EndDisabled();

        if ( removeSelected ) {
            // Apply removal after drawing so validation and the import count use
            // one queue snapshot. The next frame displays the remaining sources.
            upload.mSelectedPath = std::min( upload.mSelectedPath, upload.mDroppedPaths.size() - 1 );
            upload.mDroppedPaths.erase( upload.mDroppedPaths.begin() + upload.mSelectedPath );
            upload.mSelectedPath = upload.mDroppedPaths.empty() ? 0 :
                std::min( upload.mSelectedPath, upload.mDroppedPaths.size() - 1 );
            upload.mError.clear();

            return AssetImportDialogAction::eNone;
        }

        return action;
    }

}// namespace mikoto::editor
