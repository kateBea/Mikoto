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

#include <fmt/format.h>

#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Scripting/Behaviour/ScriptableAssetFile.hh>

#include <Application/GameClassesEditor.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    // A class as the game layer names it: a Lua file is its class, so Lua names none.
    static auto MakeReference( const ScriptClassEntry &entry ) -> scene::GameClassReference {
        return {
            .mLanguage = eastl::string{ scripting::GetScriptLanguageName( entry.mLanguage ) },
            .mSource = entry.mSource.GetC_Str(),
            .mClass = entry.mLanguage == scripting::ScriptLanguage::eLua ? eastl::string{} : entry.mSchema.mClassName,
        };
    }

    static auto GetLabel( const ScriptClassEntry &entry ) -> eastl::string {
        return fmt::format( "{} ( {} )", entry.mSchema.mClassName.c_str(), scripting::GetScriptLanguageName( entry.mLanguage ).data() ).c_str();
    }

    auto GameClassesEditor::DrawPicker( const char *label, const scene::GameClassReference &current, scripting::BehaviourClassKind kind,
        eastl::span<const ScriptClassEntry> catalog, bool editable ) -> eastl::optional<scene::GameClassReference> {
        const ScriptClassEntry *selected{};

        for ( const auto &entry: catalog ) {
            if ( entry.mSchema.mKind == kind && MakeReference( entry ) == current ) {
                selected = &entry;
            }
        }

        // A class the project no longer has still shows, by its saved name.
        const auto preview{ selected ? GetLabel( *selected )
                            : current.IsEmpty()                ? MKT_LOC( "game_class_none" )
                                                                : eastl::string{ current.mClass.empty() ? current.mSource : current.mClass } };
        eastl::optional<scene::GameClassReference> picked{};
        ImGui::BeginDisabled( !editable );

        if ( ImGui::BeginCombo( PropertyLabel( label ).c_str(), preview.c_str() ) ) {
            if ( ImGui::Selectable( MKT_LOC( "game_class_none" ).c_str(), current.IsEmpty() ) && !current.IsEmpty() ) {
                picked = scene::GameClassReference{};
            }

            for ( const auto &entry: catalog ) {
                if ( entry.mSchema.mKind != kind ) {
                    continue;
                }

                if ( ImGui::Selectable( GetLabel( entry ).c_str(), &entry == selected ) && &entry != selected ) {
                    picked = MakeReference( entry );
                }
            }

            ImGui::EndCombo();
        }

        ImGui::EndDisabled();
        return picked;
    }

    auto GameClassesEditor::DrawProject( const scripting::GameClasses &classes, eastl::span<const ScriptClassEntry> catalog, bool editable )
            -> eastl::optional<scripting::GameClasses> {
        auto edited{ classes };
        bool changed{};

        if ( auto picked{ DrawPicker( MKT_LOC( "preferences_game_instance" ).c_str(), classes.mGameInstance, scripting::BehaviourClassKind::eGameInstance, catalog, editable ) } ) {
            edited.mGameInstance = *picked;
            changed = true;
        }

        if ( auto picked{ DrawPicker( MKT_LOC( "preferences_default_game_mode" ).c_str(), classes.mGameMode, scripting::BehaviourClassKind::eGameMode, catalog, editable ) } ) {
            edited.mGameMode = *picked;
            changed = true;
        }

        if ( auto picked{ DrawPicker( MKT_LOC( "preferences_default_game_state" ).c_str(), classes.mGameState, scripting::BehaviourClassKind::eGameState, catalog, editable ) } ) {
            edited.mGameState = *picked;
            changed = true;
        }

        return changed ? eastl::optional<scripting::GameClasses>{ edited } : eastl::nullopt;
    }

    auto GameClassesEditor::DrawScene( const scene::SceneGameRules &rules, eastl::span<const ScriptClassEntry> catalog, bool editable )
            -> eastl::optional<scene::SceneGameRules> {
        auto edited{ rules };
        bool changed{};

        if ( auto picked{ DrawPicker( MKT_LOC( "preferences_scene_game_mode" ).c_str(), rules.mGameMode, scripting::BehaviourClassKind::eGameMode, catalog, editable ) } ) {
            edited.mGameMode = *picked;
            changed = true;
        }

        if ( auto picked{ DrawPicker( MKT_LOC( "preferences_scene_game_state" ).c_str(), rules.mGameState, scripting::BehaviourClassKind::eGameState, catalog, editable ) } ) {
            edited.mGameState = *picked;
            changed = true;
        }

        return changed ? eastl::optional<scene::SceneGameRules>{ edited } : eastl::nullopt;
    }

}// namespace mikoto::editor
