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

#include <fstream>

#include <imgui.h>

#include <Core/String.hh>
#include <Logging/Logger.hh>
#include <ImGui/ImGuiWidget.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Text/LocalizationService.hh>
#include <Ui/RmlUiService.hh>

#include <Application/EditorPaths.hh>
#include <Application/UiDocumentInspector.hh>

namespace mikoto::editor {

    static constexpr core::f32 kClearButtonWidth{ 24.0f };
    static constexpr core::f32 kSizeSpeed{ 0.01f };
    static constexpr core::f32 kMaxPanelSize{ 100.0f };
    static constexpr core::f32 kResolutionSpeed{ 4.0f };
    static constexpr core::i32 kMaxOrder{ 1000 };

    // Where Bake writes documents built by scripts, inside the project's assets.
    static constexpr core::cstr kBakedFolder{ "UI" };

    // New documents start from these templates, with ${Name} replaced by the new file's name.
    static constexpr core::cstr kTemplateFolder{ "Ui" };
    static constexpr core::cstr kDocumentTemplate{ "Document.rml" };
    static constexpr core::cstr kStyleTemplate{ "Document.rcss" };
    static constexpr eastl::string_view kNameToken{ "${Name}" };

    static auto WriteText( const std::filesystem::path &path, const eastl::string &text ) -> bool {
        std::ofstream file{ path, std::ios::binary | std::ios::trunc };
        file.write( text.data(), static_cast<std::streamsize>( text.size() ) );
        return static_cast<bool>( file );
    }

    // A template's text with every ${Name} replaced; empty when the file cannot be read.
    static auto ReadTemplate( const core::cstr file, const eastl::string_view name ) -> eastl::string {
        const auto path{ GetEditorPaths().mTemplates / kTemplateFolder / file };
        std::ifstream stream{ path, std::ios::binary };

        if ( !stream ) {
            MKT_CORE_LOGGER_ERROR( "UI document: the template {} is missing.", filesystem::Path{ path }.GetC_Str() );
            return {};
        }

        const std::string contents{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        eastl::string text{ contents.data(), contents.size() };

        for ( auto at{ text.find( kNameToken.data(), 0, kNameToken.size() ) }; at != eastl::string::npos;
              at = text.find( kNameToken.data(), at + name.size(), kNameToken.size() ) ) {
            text.replace( at, kNameToken.size(), name.data(), name.size() );
        }

        return text;
    }

    auto UiDocumentInspector::CreateDocument( const std::filesystem::path &path ) -> bool {
        const auto stem{ path.stem().string() };
        const eastl::string_view name{ stem.data(), stem.size() };
        auto style{ path };
        style.replace_extension( ".rcss" );

        const auto document{ ReadTemplate( kDocumentTemplate, name ) };

        if ( document.empty() || !WriteText( path, document ) ) {
            return false;
        }

        // A style sheet of that name already there is kept.
        if ( std::filesystem::exists( style ) ) {
            return true;
        }

        const auto sheet{ ReadTemplate( kStyleTemplate, name ) };
        return !sheet.empty() && WriteText( style, sheet );
    }

    // A document scripts built ( UiDocument.LoadRml ) becomes a file the component opens.
    static auto Bake( scene::UiDocumentComponent &document, const ui::UiDocument &opened, const scene::World *world, const core::u64 owner ) -> bool {
        const auto *actor{ world ? world->FindByID( owner ) : nullptr };
        const eastl::string name{ actor ? actor->GetComponent<scene::TagComponent>().GetTag() : eastl::string{ "Interface" } };

        auto folder{ scripting::ProjectScripts::GetAssetsDirectory().GetPathTyped<std::filesystem::path>() / kBakedFolder };
        std::error_code error{};
        std::filesystem::create_directories( folder, error );

        const auto path{ folder / std::filesystem::path{ ( name + kUiDocumentExtension ).c_str() } };

        if ( !WriteText( path, opened.GetDescription().mSource ) ) {
            return false;
        }

        document.mPath = scripting::ProjectScripts::MakeRelative( filesystem::Path{ path } );
        return true;
    }

    // The file: its path, a drop target for RML files from the Content Browser, and a clear button.
    static auto DrawFile( eastl::string &path ) -> bool {
        bool changed{};
        eastl::string text{ path.empty() ? MKT_LOC( "ui_document_none" ) : path };

        ImGui::SetNextItemWidth( ImGui::CalcItemWidth() - kClearButtonWidth );
        ImGui::InputText( "##UiDocumentFile", text.data(), text.size() + 1, ImGuiInputTextFlags_ReadOnly );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "ui_document_file_help" ).c_str() );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kUiDocumentDragPayload ) } ) {
                const filesystem::Path dropped{ static_cast<const char *>( payload->Data ) };
                path = scripting::ProjectScripts::MakeRelative( dropped );
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::SameLine( 0.0f, 0.0f );

        if ( ImGui::Button( "x##UiDocumentClear", ImVec2{ kClearButtonWidth, 0.0f } ) ) {
            changed = !path.empty();
            path.clear();
        }

        ImGui::SameLine();
        ImGui::TextUnformatted( MKT_LOC( "ui_document_file" ).c_str() );
        return changed;
    }

    static auto DrawSpace( scene::UiDocumentComponent &document ) -> bool {
        bool changed{};

        const eastl::string names[]{ MKT_LOC( "ui_document_space_screen" ), MKT_LOC( "ui_document_space_world" ) };
        auto space{ static_cast<core::i32>( document.mSpace ) };

        if ( ImGui::BeginCombo( MKT_LOC( "ui_document_space" ).c_str(), names[space].c_str() ) ) {
            for ( core::i32 index{}; index < static_cast<core::i32>( eastl::size( names ) ); ++index ) {
                if ( ImGui::Selectable( names[index].c_str(), index == space ) ) {
                    document.mSpace = static_cast<scene::UiDocumentSpace>( index );
                    changed = index != space;
                }
            }

            ImGui::EndCombo();
        }

        if ( document.mSpace != scene::UiDocumentSpace::eWorld ) {
            return changed;
        }

        changed |= ImGui::DragFloat2( MKT_LOC( "ui_document_world_size" ).c_str(), &document.mWorldSize.x, kSizeSpeed, kSizeSpeed, kMaxPanelSize );

        core::i32 resolution[2]{ static_cast<core::i32>( document.mResolution.x ), static_cast<core::i32>( document.mResolution.y ) };

        if ( ImGui::DragInt2( MKT_LOC( "ui_document_resolution" ).c_str(), resolution, kResolutionSpeed, 1, static_cast<core::i32>( scene::kUiPanelMaxResolution ) ) ) {
            document.mResolution = core::uint2{ static_cast<core::u32>( resolution[0] ), static_cast<core::u32>( resolution[1] ) };
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "ui_document_resolution_help" ).c_str() );

        changed |= imgui::widget::ToggleSwitch( MKT_LOC( "ui_document_interactive" ).c_str(), document.mInteractive );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "ui_document_interactive_help" ).c_str() );
        return changed;
    }

    // Whether it opened, and the tools: reload from disk, bake a scripted document to a file,
    // RmlUi's element inspector. Returns true when Bake gave the component its file.
    static auto DrawTools( scene::UiDocumentComponent &document, const scene::World *world, const core::u64 owner ) -> bool {
        auto *service{ ui::RmlUiService::GetPtr() };
        const auto *opened{ service ? service->FindDocument( world, owner ) : nullptr };
        bool changed{};

        if ( !service || ( document.mPath.empty() && !opened ) ) {
            return changed;
        }

        const auto loaded{ opened && opened->IsLoaded() };
        ImGui::TextDisabled( "%s", MKT_LOC( loaded ? "ui_document_status_open" : "ui_document_status_failed" ).c_str() );

        if ( !document.mPath.empty() && ImGui::Button( MKT_LOC( "ui_document_reload" ).c_str() ) ) {
            service->ReloadDocuments( document.mPath );
        }

        if ( opened && !opened->GetDescription().mSource.empty() ) {
            if ( ImGui::Button( MKT_LOC( "ui_document_bake" ).c_str() ) ) {
                changed = Bake( document, *opened, world, owner );
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "ui_document_bake_help" ).c_str() );
        }

        ImGui::SameLine();

        auto inspecting{ service->IsDebuggerVisible() };

        if ( imgui::widget::ToggleSwitch( MKT_LOC( "ui_document_inspect" ).c_str(), inspecting ) ) {
            service->SetDebuggerVisible( inspecting );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "ui_document_inspect_help" ).c_str() );
        return changed;
    }

    auto UiDocumentInspector::DrawUiDocument( scene::UiDocumentComponent &document, scene::World *world, const core::u64 owner ) -> bool {
        bool changed{};
        ImGui::PushID( "UiDocument" );

        changed |= DrawFile( document.mPath );
        changed |= imgui::widget::ToggleSwitch( MKT_LOC( "ui_document_visible" ).c_str(), document.mVisible );
        changed |= ImGui::DragInt( MKT_LOC( "ui_document_order" ).c_str(), &document.mOrder, 1.0f, -kMaxOrder, kMaxOrder );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "ui_document_order_help" ).c_str() );

        changed |= DrawSpace( document );

        ImGui::Spacing();
        changed |= DrawTools( document, world, owner );

        ImGui::PopID();
        return changed;
    }

}// namespace mikoto::editor
