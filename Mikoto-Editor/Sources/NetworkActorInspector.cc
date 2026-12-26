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


#include <EASTL/algorithm.h>

#include <imgui.h>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>

#include <Multiplayer/MultiplayerSystem.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/NetworkActorComponent.hh>
#include <Scene/World.hh>

#include <Scripting/Api/AnimatableProperties.hh>
#include <Scripting/Api/ScriptContext.hh>

#include <Text/LocalizationService.hh>

#include <Application/NetworkActorInspector.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SequenceKeyMenu.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    static constexpr f32 kMostRange{ 10000.0f };
    static constexpr f32 kMostPriority{ 100.0f };

    /** A combo of an enum's values, by their localization keys. */
    template<typename Enum, usize kCount>
    static auto DrawChoice( const cstr nameKey, const cstr helpKey, Enum &value, const cstr ( &keys )[kCount] ) -> bool {
        const auto current{ eastl::min( static_cast<usize>( value ), kCount - 1 ) };
        bool changed{};
        NextProperty( MKT_LOC( nameKey ), MKT_LOC( helpKey ) );
        ImGui::PushID( nameKey );

        if ( ImGui::BeginCombo( "##Choice", MKT_LOC( keys[current] ).c_str() ) ) {
            for ( usize index{}; index < kCount; ++index ) {
                if ( ImGui::Selectable( MKT_LOC( keys[index] ).c_str(), index == current ) ) {
                    value = static_cast<Enum>( index );
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        ImGui::PopID();
        return changed;
    }

    // Whose it is, while the game runs.
    static auto DrawOwner( const scene::NetworkActorComponent &network, const scene::World &world ) -> void {
        const auto *system{ multiplayer::MultiplayerSystem::Find( world ) };

        if ( !system || system->GetRole() == multiplayer::NetworkRole::eOffline ) {
            return;
        }

        const auto *player{ network.mOwner != multiplayer::kNobody ? system->GetSession().FindPlayer( network.mOwner ) : nullptr };
        const auto text{ player ? string::Format( "{} ({})", player->mName, network.mOwner ) : eastl::string{ MKT_LOC( "network_server" ) } };
        NextProperty( MKT_LOC( "network_actor_owner" ), MKT_LOC( "network_actor_owner_help" ) );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( text.c_str() );
    }

    // The component properties that travel, and a menu of those the actor has.
    static auto DrawProperties( scene::Actor &actor, eastl::vector<eastl::string> &properties ) -> bool {
        bool changed{};
        ImGui::SeparatorText( MKT_LOC( "network_actor_properties" ).c_str() );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "network_actor_properties_help" ).c_str() );

        for ( usize index{}; index < properties.size(); ++index ) {
            ImGui::PushID( static_cast<int>( index ) );

            if ( imgui::widget::IconButton( "##Remove", ICON_MD_CLOSE, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                properties.erase( properties.begin() + static_cast<ptrdiff_t>( index ) );
                ImGui::PopID();
                return true;
            }

            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( properties[index].c_str() );
            ImGui::PopID();
        }

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_ADD, MKT_LOC( "network_actor_add_property" ) ).c_str() ) ) {
            ImGui::OpenPopup( "NetworkProperties" );
        }

        if ( ImGui::BeginPopup( "NetworkProperties" ) ) {
            if ( const auto *property{ DrawAnimatablePropertyMenus( actor ) } ) {
                const eastl::string name{ property->mName };

                if ( eastl::find( properties.begin(), properties.end(), name ) == properties.end() ) {
                    properties.push_back( name );
                    changed = true;
                }
            }

            ImGui::EndPopup();
        }

        return changed;
    }

    auto DrawNetworkActor( scene::Actor &actor, const scene::World &world ) -> bool {
        static constexpr cstr kRelevance[]{ "network_relevance_distance", "network_relevance_always", "network_relevance_owner", "network_relevance_team" };
        static constexpr cstr kSmoothing[]{ "network_smoothing_interpolate", "network_smoothing_none" };

        auto &network{ actor.GetComponent<scene::NetworkActorComponent>() };
        bool changed{};
        ImGui::PushID( "NetworkActor" );

        if ( BeginPropertyTable( "##NetworkActor" ) ) {
            DrawOwner( network, world );
            changed |= DrawChoice( "network_actor_relevance", "network_actor_relevance_help", network.mRelevance, kRelevance );

            if ( network.mRelevance == scene::NetworkRelevance::eDistance ) {
                changed |= DrawFloatRow( "network_actor_range", network.mRange, { 0.0f, kMostRange }, "%.0f m", true, "network_actor_range_help" );
            }

            changed |= DrawFloatRow( "network_actor_priority", network.mPriority, { 0.0f, kMostPriority }, "%.1f", true, "network_actor_priority_help" );
            changed |= DrawSwitchRow( "network_actor_movement", network.mSendsMovement, "network_actor_movement_help" );

            if ( network.mSendsMovement ) {
                changed |= DrawChoice( "network_actor_smoothing", "network_actor_smoothing_help", network.mSmoothing, kSmoothing );
            }

            ImGui::EndTable();
        }

        changed |= DrawProperties( actor, network.mProperties );
        ImGui::PopID();
        return changed;
    }

}// namespace mikoto::editor
