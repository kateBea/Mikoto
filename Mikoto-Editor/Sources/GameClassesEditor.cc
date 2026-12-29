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

#include <EASTL/algorithm.h>

#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Scripting/Behaviour/ScriptableAssetFile.hh>

#include <Application/GameClassesEditor.hh>
#include <Application/SettingsForm.hh>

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

    auto GameClassesEditor::DrawPicker( SettingsForm &form, const core::cstr nameKey, scene::GameClassReference &picked, const scripting::BehaviourClassKind kind,
        const eastl::span<const ScriptClassEntry> catalog ) -> bool {
        return form.Row( nameKey, picked.IsEmpty(), nullptr, [&] {
            const auto selected{ eastl::find_if( catalog.begin(), catalog.end(), [&]( const ScriptClassEntry &entry ) {
                return entry.mSchema.mKind == kind && MakeReference( entry ) == picked;
            } ) };

            // A class that the project no longer has still shows, by its saved name.
            const auto missing{ picked.IsEmpty() ? MKT_LOC( "game_class_none" ) : eastl::string{ picked.mClass.empty() ? picked.mSource : picked.mClass } };
            const auto shown{ selected != catalog.end() ? GetLabel( *selected ) : missing };

            if ( !imgui::widget::BeginDropdown( "##Value", shown.c_str() ) ) {
                return false;
            }

            const auto before{ picked };

            if ( ImGui::Selectable( MKT_LOC( "game_class_none" ).c_str(), before.IsEmpty() ) ) {
                picked = {};
            }

            for ( auto entry{ catalog.begin() }; entry != catalog.end(); ++entry ) {
                if ( entry->mSchema.mKind == kind && ImGui::Selectable( GetLabel( *entry ).c_str(), entry == selected ) ) {
                    picked = MakeReference( *entry );
                }
            }

            ImGui::EndCombo();
            return !( picked == before );
        }, [&] { picked = {}; } );
    }

    auto GameClassesEditor::DrawProject( SettingsForm &form, const scripting::GameClasses &classes, const eastl::span<const ScriptClassEntry> catalog )
            -> eastl::optional<scripting::GameClasses> {
        using enum scripting::BehaviourClassKind;
        auto edited{ classes };
        bool changed{ DrawPicker( form, "preferences_game_instance", edited.mGameInstance, eGameInstance, catalog ) };
        changed |= DrawPicker( form, "preferences_default_game_mode", edited.mGameMode, eGameMode, catalog );
        changed |= DrawPicker( form, "preferences_default_game_state", edited.mGameState, eGameState, catalog );
        return changed ? eastl::optional<scripting::GameClasses>{ edited } : eastl::nullopt;
    }

    auto GameClassesEditor::DrawScene( SettingsForm &form, const scene::SceneGameRules &rules, const eastl::span<const ScriptClassEntry> catalog )
            -> eastl::optional<scene::SceneGameRules> {
        using enum scripting::BehaviourClassKind;
        auto edited{ rules };
        bool changed{ DrawPicker( form, "preferences_scene_game_mode", edited.mGameMode, eGameMode, catalog ) };
        changed |= DrawPicker( form, "preferences_scene_game_state", edited.mGameState, eGameState, catalog );
        return changed ? eastl::optional<scene::SceneGameRules>{ edited } : eastl::nullopt;
    }

}// namespace mikoto::editor
