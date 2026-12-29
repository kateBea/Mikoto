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

#include <Core/String.hh>

#include <Text/LocalizationService.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/World.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>

#include <Panels/SimulationSettingsPanel.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SceneUndo.hh>

namespace mikoto::editor {
    using namespace mikoto::physics;

    SimulationSettingsPanel::SimulationSettingsPanel( const SimulationSettingsPanelCreateInfo& info )
        : Panel{ "Simulation Settings", "Simulation Settings", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
    }

    auto SimulationSettingsPanel::OnRender( core::f32 ) -> void {
        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( { 560, 400 }, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        auto *scene{ mState->mActiveScene };
        auto *physicsWorld{ scene ? scene->GetPhysics() : nullptr };

        if ( scene ) {
            DrawPhysicsEngine( *scene, physicsWorld );
        }

        if ( physicsWorld ) {
            auto gravity{ physicsWorld->GetGravity() };

            if ( ImGui::DragFloat3( PropertyLabel( imgui::widget::LocalizedLabel( "simulation_settings_gravity_m_s", "Gravity (m/s²)" ) ).c_str(), &gravity.x, 0.05f, -1000, 1000, "%.3f", ImGuiSliderFlags_AlwaysClamp ) ) {
                physicsWorld->SetGravity( gravity );
            }

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "simulation_settings_earth_gravity", "Earth gravity" ).c_str() ) ) {
                physicsWorld->SetGravity( { 0, -9.80665f, 0 } );
            }

            ImGui::Text( MKT_LOC( "simulation_settings_bodies" ).c_str(), static_cast<unsigned long long>( physicsWorld->GetBodyCount() ) );
            mRecorder.Draw( *mState, *physicsWorld );

            ImGui::SeparatorText( MKT_LOC( "simulation_settings_collision_layers" ).c_str() );

            ImGui::TextUnformatted( MKT_LOC( "simulation_settings_collision_layer_rules" ).c_str() );

            ImGui::TextWrapped( "%s", MKT_LOC( "simulation_settings_the_current_broad_phase_uses_two_engine_defined_layers_body" ).c_str() );
            ImGui::TextWrapped( "%s", MKT_LOC( "simulation_settings_gravity_applies_to_the_active_scene_during_play_changes_affect" ).c_str() );
        }
        else {
            ImGui::TextDisabled( "%s", MKT_LOC( "simulation_settings_open_a_scene_to_configure_simulation" ).c_str() );
        }

        ImGui::End();
    }

    // The scene's physics choice: saved with the scene, undoable, and applied by
    // rebuilding the scene's physics world at the next update.
    auto SimulationSettingsPanel::DrawPhysicsEngine( scene::World &scene, const PhysicsSceneBridge *physics ) -> void {
        ImGui::SeparatorText( MKT_LOC( "simulation_settings_physics_engine" ).c_str() );

        const auto settings{ scene.GetPhysicsSettings() };
        const auto edit = [&]( const PhysicsSceneSettings &changed ) {
            EditSceneSettings( *mState, MKT_LOC( "undo_physics_settings" ), [&]( scene::World &world ) {
                world.SetPhysicsSettings( changed );
            } );
        };

        // Dimension.
        constexpr eastl::array kDimensionLabels{ "3D", "2D" };
        auto dimension{ static_cast<int>( settings.mDimension ) };

        if ( ImGui::Combo( PropertyLabel( imgui::widget::LocalizedLabel( "simulation_settings_dimension", "Dimension" ) ).c_str(), &dimension, kDimensionLabels.data(), static_cast<int>( kDimensionLabels.size() ) ) ) {
            auto changed{ settings };
            changed.mDimension = static_cast<PhysicsDimension>( dimension );
            edit( changed );
        }

        // Engine: automatic, then every backend in table order.
        const auto automatic{ MKT_LOC( "simulation_settings_automatic" ) };
        eastl::array<const char *, kPhysicsBackendCount + 1> backends{};
        backends[0] = automatic.c_str();

        for ( core::usize index{}; index < kPhysicsBackendCount; ++index ) {
            backends[index + 1] = kPhysicsBackendNames[index];
        }

        auto backend{ settings.mBackend ? static_cast<int>( *settings.mBackend ) + 1 : 0 };

        if ( ImGui::Combo( PropertyLabel( imgui::widget::LocalizedLabel( "simulation_settings_backend", "Engine" ) ).c_str(), &backend, backends.data(), static_cast<int>( backends.size() ) ) ) {
            auto changed{ settings };
            changed.mBackend = backend == 0 ? eastl::optional<PhysicsBackend>{} : eastl::optional<PhysicsBackend>{ static_cast<PhysicsBackend>( backend - 1 ) };
            edit( changed );
        }

        // The gravity of a celestial body, saved with the scene.
        const eastl::array gravityLabels{ MKT_LOC( "simulation_settings_earth" ), MKT_LOC( "simulation_settings_moon" ),
            MKT_LOC( "simulation_settings_mars" ), MKT_LOC( "simulation_settings_jupiter" ) };
        eastl::array<const char *, gravityLabels.size()> gravityNames{};

        for ( core::usize index{}; index < gravityLabels.size(); ++index ) {
            gravityNames[index] = gravityLabels[index].c_str();
        }

        auto gravityBody{ static_cast<int>( settings.mGravityBody ) };

        if ( ImGui::Combo( PropertyLabel( imgui::widget::LocalizedLabel( "simulation_settings_gravity_body", "Gravity of" ) ).c_str(), &gravityBody, gravityNames.data(), static_cast<int>( gravityNames.size() ) ) ) {
            auto changed{ settings };
            changed.mGravityBody = static_cast<GravityBody>( gravityBody );
            edit( changed );
        }

        // How many pieces of destructible things may lie around.
        static constexpr int kMostDebris{ 4096 };
        auto debris{ static_cast<int>( settings.mMostDebris ) };

        if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( "simulation_settings_most_debris" ) ).c_str(), &debris, 0, kMostDebris, "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
            auto changed{ settings };
            changed.mMostDebris = static_cast<core::u32>( debris );
            edit( changed );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "simulation_settings_most_debris_help" ).c_str() );

        // How many bodies the engine sets memory aside for: from what the scene has, or a number of its own.
        const auto getName{ [&]( const eastl::optional<core::u32> &bodies ) { return bodies ? string::Format( "{}", *bodies ) : automatic; } };

        if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( "simulation_settings_most_bodies" ) ).c_str(), getName( settings.mMostBodies ).c_str() ) ) {
            const auto offer{ [&]( const eastl::optional<core::u32> &bodies ) {
                if ( ImGui::Selectable( getName( bodies ).c_str(), bodies == settings.mMostBodies ) && bodies != settings.mMostBodies ) {
                    auto changed{ settings };
                    changed.mMostBodies = bodies;
                    edit( changed );
                }
            } };

            offer( {} );

            for ( auto bodies{ PhysicsWorldLimits::kLeastMaxActors }; bodies <= PhysicsWorldLimits::kMostMaxActors; bodies *= 2 ) {
                offer( bodies );
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "simulation_settings_most_bodies_help" ).c_str() );

        ImGui::TextDisabled( "%s", MKT_LOC( "simulation_settings_rebuild_note" ).c_str() );

        if ( !physics ) {
            ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eWarning ), "%s", MKT_LOC( "simulation_settings_no_engine" ).c_str() );
            return;
        }

        ImGui::Text( MKT_LOC( "simulation_settings_engine_in_use" ).c_str(), physics->GetEngine().GetName().data() );

        if ( imgui::widget::Section( "simulation_settings_capabilities" ) ) {
            const auto capabilities{ physics->GetCapabilities() };

            for ( const auto &entry: kPhysicsCapabilityNames ) {
                const bool enabled{ HasCapabilities( capabilities, entry.mCapability ) };
                ImGui::TextColored( enabled ? imgui::GetColor( imgui::ThemeColor::eSuccess ) : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ), "%s %s", enabled ? "+" : "-", entry.mName );
            }
        }
    }
}// namespace mikoto::editor
