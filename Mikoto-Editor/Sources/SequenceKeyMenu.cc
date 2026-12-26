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


#include <EASTL/string_view.h>

#include <imgui.h>

#include <Application/EditorState.hh>
#include <Application/SequenceKeyMenu.hh>
#include <Core/String.hh>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>
#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    /** The values the user has named, a menu for each script, material and particle effect. */
    static auto DrawNamedPropertyMenus( scene::Actor &actor ) -> const scripting::api::AnimatableProperty * {
        const auto properties{ scripting::api::CollectNamedProperties( actor ) };
        const scripting::api::AnimatableProperty *chosen{};

        for ( usize index{}; index < properties.size(); ) {
            const eastl::string_view component{ properties[index]->mComponent };
            // A menu of the component's own properties may have the same name.
            const auto open{ ImGui::BeginMenu( string::Format( "{} ( {} )##Named", properties[index]->mComponent, MKT_LOC( "seq_named" ) ).c_str() ) };

            for ( ; index < properties.size() && component == properties[index]->mComponent; ++index ) {
                if ( open && ImGui::MenuItem( properties[index]->mProperty ) ) {
                    chosen = properties[index];
                }
            }

            if ( open ) {
                ImGui::EndMenu();
            }
        }

        return chosen;
    }

    auto DrawAnimatablePropertyMenus( scene::Actor &actor ) -> const scripting::api::AnimatableProperty * {
        const auto properties{ scripting::api::GetAnimatableProperties() };
        const scripting::api::AnimatableProperty *chosen{};

        for ( usize index{}; index < properties.size(); ) {
            const eastl::string_view component{ properties[index].mComponent };
            const auto open{ properties[index].mExists( properties[index], actor ) && ImGui::BeginMenu( properties[index].mComponent ) };

            for ( ; index < properties.size() && component == properties[index].mComponent; ++index ) {
                if ( open && ImGui::MenuItem( properties[index].mProperty ) ) {
                    chosen = &properties[index];
                }
            }

            if ( open ) {
                ImGui::EndMenu();
            }
        }

        const auto *named{ DrawNamedPropertyMenus( actor ) };
        return chosen ? chosen : named;
    }

    auto DrawSequenceKeyButton( EditorState &state, scene::Actor &actor ) -> void {
        if ( !state.mTakesSequenceKeys ) {
            return;
        }

        if ( imgui::widget::IconLabelButton( "##SequenceKey", ICON_MDI_RHOMBUS, MKT_LOC( "seq_key_menu" ), false, { -1.0f, ImGui::GetFrameHeight() } ) ) {
            ImGui::OpenPopup( "SequenceKeyMenu" );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "seq_key_menu_help" ).c_str() );

        if ( !ImGui::BeginPopup( "SequenceKeyMenu" ) ) {
            return;
        }

        const auto id{ static_cast<u64>( actor.GetComponent<scene::TagComponent>().GetGuid() ) };
        const auto item{ [&]( const cstr key, const TransformParts &parts ) {
            if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( key ).c_str() ) ) {
                state.mSequenceKey.Request( { .mActor = id, .mParts = parts } );
            }
        } };
        item( "seq_track_transform", {} );
        item( "inspector_translation", { .mPosition = true, .mRotation = false, .mScale = false } );
        item( "inspector_rotation", { .mPosition = false, .mRotation = true, .mScale = false } );
        item( "inspector_scale", { .mPosition = false, .mRotation = false, .mScale = true } );
        ImGui::Separator();

        if ( const auto *property{ DrawAnimatablePropertyMenus( actor ) } ) {
            state.mSequenceKey.Request( { .mActor = id, .mProperty = property->mName } );
        }

        ImGui::EndPopup();
    }

}// namespace mikoto::editor
