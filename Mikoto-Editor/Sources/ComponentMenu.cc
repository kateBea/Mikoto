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

#include <Core/Profiler.hh>
#include <Text/LocalizationService.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>

#include <Panels/ComponentMenu.hh>

#include <Application/BehaviourInspector.hh>
#include <Application/ComponentCatalog.hh>
#include <Application/EditorState.hh>
#include <Application/ScriptClassCatalog.hh>
#include <Application/SceneUndo.hh>

namespace mikoto::editor {
    static constexpr float kSearchWidth{ 220.0f };

    static auto AddWithUndo( EditorState& state, scene::Actor& entity, const eastl::string_view name, const auto& add ) -> void {
        eastl::string undoLabel{ MKT_LOC( "undo_add_component" ) };
        undoLabel += " ";
        undoLabel.append( name.data(), name.size() );

        const core::u64 id{ entity.GetComponent<scene::TagComponent>().GetGuid() };
        const ScopedActorEdit edit{ state, undoLabel, eastl::span<const core::u64>{ &id, 1 } };
        add();
        ImGui::CloseCurrentPopup();
    }

    static auto DrawItem( EditorState& state, scene::Actor& entity, const ImGuiTextFilter& filter, const ComponentEntry& entry ) -> void {
        const eastl::string text{ entry.mTranslation ? MKT_LOC( entry.mTranslation ) : entry.mLabel };

        if ( !filter.PassFilter( text.c_str() ) ) {
            return;
        }

        ImGui::PushID( entry.mTypeName.data(), entry.mTypeName.data() + entry.mTypeName.size() );

        if ( ImGui::MenuItem( text.c_str(), nullptr, false, entry.mIsAvailable( state.mActiveScene, entity ) ) ) {
            AddWithUndo( state, entity, text, [&]() { entry.mAdd( entity ); } );
        }

        ImGui::PopID();
    }

    // Filtering lists every match flat; otherwise each category is a submenu.
    static auto DrawCategory( EditorState& state, scene::Actor& entity, const ImGuiTextFilter& filter, const ComponentCategory category ) -> void {
        if ( !filter.IsActive() && !ImGui::BeginMenu( GetCategoryName( category ) ) ) {
            return;
        }

        for ( const auto& entry: GetComponentCatalog() ) {
            if ( entry.mCategory == category ) {
                DrawItem( state, entity, filter, entry );
            }
        }

        if ( !filter.IsActive() ) {
            ImGui::EndMenu();
        }
    }

    // The project's behaviour classes ( Unity lists scripts with the components ).
    static auto DrawScripting( EditorState& state, scene::Actor& entity, const ImGuiTextFilter& filter ) -> void {
        if ( !filter.IsActive() && !ImGui::BeginMenu( "Scripting" ) ) {
            return;
        }

        if ( const auto* entry{ BehaviourInspector::DrawAddMenu( entity, filter ) } ) {
            AddWithUndo( state, entity, entry->mSchema.mClassName, [&]() { BehaviourInspector::AddBehaviour( entity, *entry ); } );
        }

        if ( !filter.IsActive() ) {
            ImGui::EndMenu();
        }
    }

    auto DrawAddComponentMenu( EditorState& state, scene::Actor* entity ) -> void {
        if ( !entity ) {
            return;
        }

        static ImGuiTextFilter filter{};
        imgui::widget::SearchFilter( "##ComponentSearch", filter, MKT_LOC( "hierarchy_search_filter" ), kSearchWidth );

        DrawCategory( state, *entity, filter, ComponentCategory::eCore );
        DrawCategory( state, *entity, filter, ComponentCategory::eRendering );
        DrawCategory( state, *entity, filter, ComponentCategory::ePhysics );
        DrawCategory( state, *entity, filter, ComponentCategory::eAudio );
        DrawScripting( state, *entity, filter );
        DrawCategory( state, *entity, filter, ComponentCategory::eUi );
    }
}// namespace mikoto::editor
