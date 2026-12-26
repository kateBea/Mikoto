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


#include <Assets/Fracture.hh>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/DestructibleComponent.hh>

#include <Text/LocalizationService.hh>

#include <Application/DestructibleInspector.hh>
#include <Application/EditorState.hh>
#include <Application/FractureTools.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    static constexpr core::cstr kMaterialPayload{ "CONTENT_BROWSER_TEXT_MATERIAL" };
    static constexpr core::cstr kPrefabPayload{ "CONTENT_BROWSER_TEXT_PREFAB" };
    static constexpr core::f32 kMegapascal{ 1.0e6f };
    static constexpr core::f32 kLitre{ 0.001f };

    static auto DrawFloat( const core::cstr key, core::f32 &value, const core::float2 &bounds, const core::cstr format ) -> bool {
        const bool isChanged{ DrawFloatProperty( MKT_LOC( key ), &value, bounds, format, true ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( string::Format( "{}_help", key ) ).c_str() );
        return isChanged;
    }

    static auto DrawPieces( EditorState &state, scene::DestructibleComponent &component, const core::u64 id ) -> bool {
        bool isChanged{};
        const eastl::string caption{ component.mFracture.IsEmpty() ? MKT_LOC( "destructible_no_pieces" ) : eastl::string{ component.mFracture.GetFilename() } };

        if ( ImGui::Button( string::Format( "{}{}", caption, PropertyLabel( MKT_LOC( "destructible_pieces" ) ) ).c_str() ) ) {
            const auto selected{ filesystem::OpenFileDialog( { { MKT_LOC( "destructible_pieces" ).c_str(), asset::Fracture::kExtension + 1 } } ) };

            if ( !selected.IsEmpty() ) {
                component.mFracture = selected;
                component.Repair();
                isChanged = true;
            }
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "destructible_pieces_help" ).c_str() );

        if ( const auto &fracture{ component.GetFracture() } ) {
            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "destructible_counts" ).c_str() ), fracture->mPieces.size(), fracture->mBonds.size() ).c_str() );
        }
        else if ( !component.mFracture.IsEmpty() ) {
            ImGui::TextWrapped( "%s", string::Format( "{} {}", ICON_MD_WARNING, MKT_LOC( "destructible_unreadable" ) ).c_str() );
        }

        if ( ImGui::Button( string::Format( "{} {}", ICON_MDI_BOX_CUTTER, MKT_LOC( "destructible_open_panel" ) ).c_str() ) ) {
            state.mOpen.mFracture.Request( id );
        }

        if ( component.mState.mIsBroken ) {
            ImGui::SameLine();

            if ( ImGui::Button( string::Format( "{} {}", ICON_MD_REPLAY, MKT_LOC( "destructible_repair" ) ).c_str() ) ) {
                component.Repair();
                isChanged = true;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "destructible_repair_help" ).c_str() );
        }

        return isChanged;
    }

    static auto DrawMaterial( scene::DestructibleComponent &component ) -> bool {
        bool isChanged{};
        ImGui::SeparatorText( MKT_LOC( "destructible_strength_section" ).c_str() );

        if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( "destructible_material" ) ).c_str(), MKT_LOC( "fog_preset_choose" ).c_str() ) ) {
            for ( core::usize index{}; index < kBreakableMaterialKeys.size(); ++index ) {
                if ( ImGui::Selectable( MKT_LOC( kBreakableMaterialKeys[index] ).c_str() ) ) {
                    ApplyBreakableMaterial( component, static_cast<BreakableMaterial>( index ) );
                    isChanged = true;
                }
            }

            ImGui::EndCombo();
        }

        // Megapascals read better than pascals.
        core::f32 strength{ component.mStrength / kMegapascal };

        if ( DrawFloat( "destructible_strength", strength, { 0.0f, 100.0f }, "%.3f MPa" ) ) {
            component.mStrength = strength * kMegapascal;
            isChanged = true;
        }

        isChanged |= DrawFloat( "destructible_inner_strength", component.mInnerStrength, { 0.1f, 20.0f }, "%.2f" );
        isChanged |= DrawFloat( "destructible_density", component.mDensity, { 1.0f, 20'000.0f }, "%.0f kg/m\xC2\xB3" );
        isChanged |= DrawFloat( "destructible_friction", component.mFriction, { 0.0f, 2.0f }, "%.2f" );
        isChanged |= DrawFloat( "destructible_restitution", component.mRestitution, { 0.0f, 1.0f }, "%.2f" );
        return isChanged;
    }

    static auto DrawBreaking( scene::DestructibleComponent &component ) -> bool {
        bool isChanged{};
        ImGui::SeparatorText( MKT_LOC( "destructible_breaking_section" ).c_str() );

        const auto anchors{ string::Format( "{}{}{}{}{}{}", MKT_LOC( "destructible_anchor_contact" ), '\0', MKT_LOC( "destructible_anchor_bottom" ), '\0',
            MKT_LOC( "destructible_anchor_none" ), '\0' ) };
        int anchor{ static_cast<int>( component.mAnchors ) };

        if ( DrawComboProperty( MKT_LOC( "destructible_anchors" ), &anchor, anchors.c_str() ) ) {
            component.mAnchors = static_cast<scene::DestructibleAnchors>( anchor );
            isChanged = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "destructible_anchors_help" ).c_str() );
        isChanged |= DrawSwitchProperty( MKT_LOC( "destructible_stress" ), component.mUsesStress );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "destructible_stress_help" ).c_str() );
        isChanged |= DrawFloat( "destructible_hit_speed", component.mHitSpeed, { 0.0f, 100.0f }, "%.2f m/s" );
        isChanged |= DrawFloat( "destructible_hit_radius", component.mHitRadius, { 0.01f, 20.0f }, "%.2f m" );
        return isChanged;
    }

    static auto DrawDebris( scene::DestructibleComponent &component ) -> bool {
        bool isChanged{};
        ImGui::SeparatorText( MKT_LOC( "destructible_debris_section" ).c_str() );
        isChanged |= DrawFloat( "destructible_lifetime", component.mDebris.mLifetime, { 0.0f, 600.0f }, "%.1f s" );

        // Litres read better than thousandths of a cubic metre.
        core::f32 smallest{ component.mDebris.mSmallestBody / kLitre };

        if ( DrawFloat( "destructible_smallest", smallest, { 0.0f, 1'000.0f }, "%.2f l" ) ) {
            component.mDebris.mSmallestBody = smallest * kLitre;
            isChanged = true;
        }

        ImGui::SeparatorText( MKT_LOC( "destructible_effects_section" ).c_str() );
        isChanged |= DrawPathProperty( MKT_LOC( "destructible_inside_material" ).c_str(), component.mInsideMaterial, kMaterialPayload, "destructible_inside_material_help" );
        isChanged |= DrawPathProperty( MKT_LOC( "destructible_break_effect" ).c_str(), component.mBreakEffect, kPrefabPayload, "destructible_break_effect_help" );
        isChanged |= DrawPathProperty( MKT_LOC( "destructible_hit_effect" ).c_str(), component.mHitEffect, kPrefabPayload, "destructible_hit_effect_help" );
        isChanged |= DrawFloat( "destructible_effect_seconds", component.mEffectSeconds, { 0.1f, 600.0f }, "%.1f s" );
        return isChanged;
    }

    auto DestructibleInspector::DrawDestructible( EditorState &state, scene::Actor &actor ) -> bool {
        auto &component{ actor.GetComponent<scene::DestructibleComponent>() };
        bool isChanged{};
        ImGui::PushID( "Destructible" );
        isChanged |= DrawPieces( state, component, actor.GetComponent<scene::TagComponent>().GetGuid() );
        isChanged |= DrawMaterial( component );
        isChanged |= DrawBreaking( component );
        isChanged |= DrawDebris( component );

        if ( isChanged ) {
            component.Sanitize();
        }

        ImGui::PopID();
        return isChanged;
    }
}// namespace mikoto::editor
