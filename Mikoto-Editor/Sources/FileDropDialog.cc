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

#include <exception>
#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <imgui.h>

#include <Assets/Utility.hh>

#include <Core/String.hh>

#include <Diagnostics/MemoryOwners.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Text/LocalizationService.hh>
#include <Threading/TaskService.hh>

#include <Application/FileDropDialog.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // The project goes on writing: its cache, its scenes, the clusters of its models.
    static constexpr u64 kReservedBytes{ 256ull * 1024 * 1024 };

    static constexpr usize kNamesShown{ 3 };

    auto MeasureFileDrop( FileDrop &drop ) -> void {
        drop.mSize = eastl::make_shared<FileDropSize>();

        threading::TaskService::Get()->ExecuteWorkerTask( [size = drop.mSize, files = drop.mFiles, project = drop.mProject] {
            u64 bytes{};
            u64 freeBytes{};
            eastl::string message{};

            try {
                freeBytes = filesystem::GetFreeDriveSpace( project );

                for ( const auto &file: files ) {
                    bytes += asset::GetAssetCopyBytes( file );
                }
            } catch ( const std::exception &error ) {
                message = error.what();
            }

            const std::lock_guard lock{ size->mMutex };
            size->mBytes = bytes;
            size->mFreeBytes = freeBytes;
            size->mError = eastl::move( message );
            size->mIsReady = true;
        } );
    }

    auto GetMissingBytes( const FileDrop &drop ) -> u64 {
        if ( !drop.mSize ) {
            return 0;
        }

        const std::lock_guard lock{ drop.mSize->mMutex };
        const auto needed{ drop.mSize->mBytes + kReservedBytes };
        return drop.mSize->mFreeBytes != 0 && needed > drop.mSize->mFreeBytes ? needed - drop.mSize->mFreeBytes : 0;
    }

    auto HasImportableFiles( const FileDrop &drop ) -> bool {
        return eastl::any_of( drop.mFiles.begin(), drop.mFiles.end(), IsImportable );
    }

    auto GetFileDropTitle( const FileDrop &drop ) -> eastl::string {
        if ( drop.mFiles.size() == 1 ) {
            return string::Format( fmt::runtime( MKT_LOC( "file_drop_title" ).c_str() ), drop.mFiles.front().GetFilename() );
        }

        return string::Format( fmt::runtime( MKT_LOC( "file_drop_title_many" ).c_str() ), drop.mFiles.size() );
    }

    // One file is named in the title already, so only its size is left to say.
    static auto DrawFiles( const FileDrop &drop ) -> void {
        eastl::string size{};

        {
            const std::lock_guard lock{ drop.mSize->mMutex };
            size = drop.mSize->mIsReady ? FormatMemory( drop.mSize->mBytes ) : MKT_LOC( "file_drop_measuring" );
        }

        if ( drop.mFiles.size() == 1 ) {
            const auto &file{ drop.mFiles.front() };
            const auto &text{ MKT_LOC( asset::IsFileModel( file ) ? "file_drop_model_size" : "file_drop_file_size" ) };
            ImGui::TextWrapped( "%s", string::Format( fmt::runtime( text.c_str() ), size.c_str() ).c_str() );
            imgui::widget::TooltipText( file.GetPath() );
            return;
        }

        const auto shown{ glm::min( drop.mFiles.size(), kNamesShown ) };
        eastl::string text{};

        for ( usize index{}; index < shown; ++index ) {
            text += eastl::string{ drop.mFiles[index].GetFilename() } + ", ";
        }

        if ( drop.mFiles.size() > shown ) {
            text += string::Format( fmt::runtime( MKT_LOC( "file_drop_more" ).c_str() ), drop.mFiles.size() - shown ) + ", ";
        }

        ImGui::TextWrapped( "%s", ( text + size ).c_str() );
    }

    // What one of the buttons does: its name, and a sentence that goes on from there over the whole width.
    static auto DrawExplanation( const eastl::string &name, const eastl::string &text ) -> void {
        imgui::widget::StrongText( name.c_str() );
        ImGui::SameLine( 0.0f, ImGui::CalcTextSize( " " ).x );

        const auto *end{ text.c_str() + text.size() };
        const auto *next{ ImGui::GetFont()->CalcWordWrapPosition( ImGui::GetFontSize(), text.c_str(), end, ImGui::GetContentRegionAvail().x ) };
        ImGui::TextUnformatted( text.c_str(), next );

        while ( next != end && *next == ' ' ) {
            ++next;
        }

        if ( next != end ) {
            ImGui::SetCursorPosY( ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y );
            ImGui::TextWrapped( "%s", next );
        }
    }

    // As the Content Browser would show it.
    static auto GetFolderName( const FileDrop &drop, const filesystem::Path &folder ) -> eastl::string {
        const auto relative{ folder.GetPathTyped<std::filesystem::path>().lexically_relative( drop.mProject.GetPathTyped<std::filesystem::path>() ) };
        return eastl::string{ filesystem::Path{ relative }.GetPath() };
    }

    static auto DrawFolder( FileDrop &drop ) -> void {
        static constexpr f32 kNameWidth{ 6.0f }; // In font sizes.

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( "file_drop_folder" ).c_str() );
        ImGui::SameLine( ImGui::GetFontSize() * kNameWidth );
        ImGui::SetNextItemWidth( -FLT_MIN );

        if ( imgui::widget::BeginDropdown( "##Folder", GetFolderName( drop, drop.mFolders[drop.mFolder] ).c_str() ) ) {
            for ( usize index{}; index < drop.mFolders.size(); ++index ) {
                if ( ImGui::Selectable( GetFolderName( drop, drop.mFolders[index] ).c_str(), index == drop.mFolder ) ) {
                    drop.mFolder = index;
                }
            }

            ImGui::EndCombo();
        }
    }

    // What stands in the way, or a hint.
    static auto DrawMessage( const FileDrop &drop, const bool isImportable, const u64 missingBytes ) -> void {
        eastl::string text{ drop.mError };

        if ( text.empty() ) {
            const std::lock_guard lock{ drop.mSize->mMutex };
            text = drop.mSize->mError;
        }

        if ( text.empty() && missingBytes != 0 ) {
            text = string::Format( fmt::runtime( MKT_LOC( "file_drop_no_space" ).c_str() ), FormatMemory( missingBytes ).c_str() );
        }

        const bool isProblem{ !text.empty() };

        if ( text.empty() && !isImportable ) {
            text = MKT_LOC( "file_drop_only_copy" );
        }

        if ( !text.empty() ) {
            const imgui::ImGuiScopedColor color{ ImGuiCol_Text, isProblem ? imgui::GetColor( imgui::ThemeColor::eWarning ) : ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
            ImGui::TextWrapped( "%s", text.c_str() );
        }
    }

    auto DrawRememberedAnswer( bool &isRemembered, const cstr helpKey ) -> void {
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetTickPadding() };
        imgui::widget::CheckBox( "##Remember", isRemembered );
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled( "%s", MKT_LOC( "file_drop_remember" ).c_str() );

        // The words belong to the box.
        if ( ImGui::IsItemClicked() ) {
            isRemembered = !isRemembered;
        }

        imgui::widget::TooltipText( MKT_LOC( helpKey ) );
    }

    auto DrawFileDropContents( FileDrop &drop ) -> FileDropAction {
        const bool isImportable{ HasImportableFiles( drop ) };
        const auto missingBytes{ GetMissingBytes( drop ) };
        const auto &copy{ MKT_LOC( "file_drop_copy" ) };
        const auto &import{ MKT_LOC( "file_drop_import" ) };
        DrawFiles( drop );
        ImGui::Spacing();

        if ( isImportable ) {
            DrawExplanation( copy, MKT_LOC( "file_drop_copy_text" ) );
            DrawExplanation( import, MKT_LOC( "file_drop_import_text" ) );
        }

        DrawMessage( drop, isImportable, missingBytes );
        ImGui::Spacing();
        DrawFolder( drop );
        DrawRememberedAnswer( drop.mIsRemembered, "file_drop_remember_help" );
        ImGui::Spacing();

        // Each button is an answer, so nothing has to be confirmed.
        const ImVec2 size{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f, 0.0f };
        auto action{ ImGui::IsKeyPressed( ImGuiKey_Escape ) ? FileDropAction::eCancel : FileDropAction::eNone };
        ImGui::BeginDisabled( missingBytes != 0 );

        if ( imgui::widget::AccentButton( copy.c_str(), size ) ) {
            action = FileDropAction::eCopy;
        }

        ImGui::EndDisabled();
        ImGui::SameLine();

        if ( ImGui::Button( isImportable ? import.c_str() : MKT_LOC( "editor_layer_cancel" ).c_str(), size ) ) {
            action = isImportable ? FileDropAction::eImport : FileDropAction::eCancel;
        }

        return action;
    }

}// namespace mikoto::editor
