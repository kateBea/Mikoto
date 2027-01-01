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

#include <bit>

#include <imgui.h>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>

#include <Navigation/NavigationSystem.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/TagsAndLayers.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/NavigationInspector.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    static constexpr core::f32 kSizeSpeed{ 0.05f };
    static constexpr core::f32 kBodySpeed{ 0.005f };
    static constexpr core::f32 kTurnSpeedSpeed{ 2.0f };
    static constexpr core::f32 kMostMetres{ 10'000.0f };
    static constexpr core::f32 kMostBody{ 100.0f };
    static constexpr core::f32 kMostTurnSpeed{ 10'000.0f };

    // Cells smaller than this would take forever.
    static constexpr core::f32 kLeastCells{ 0.02f };

    static constexpr ImVec4 kWarningColor{ 1.0f, 0.72f, 0.3f, 1.0f };

    static auto DrawNote( const eastl::string &text, const bool isWarning ) -> void {
        ImGui::PushStyleColor( ImGuiCol_Text, isWarning ? kWarningColor : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextWrapped( "%s", ( isWarning ? string::Format( "{} {}", ICON_MD_WARNING, text ) : text ).c_str() );
        ImGui::PopStyleColor();
    }

    static auto DrawMetres( const core::cstr key, core::f32 &value, const core::f32 speed, const core::f32 least, const core::f32 most, const core::cstr format = "%.2f m" ) -> bool {
        const bool isChanged{ ImGui::DragFloat( PropertyLabel( MKT_LOC( key ) ).c_str(), &value, speed, least, most, format, ImGuiSliderFlags_AlwaysClamp ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( string::Format( "{}_help", key ).c_str() ).c_str() );
        return isChanged;
    }

    // The layers of the project, each with a tick.
    static auto DrawLayers( core::u32 &layers ) -> bool {
        const auto &table{ scene::ProjectTagsAndLayers::Get() };
        bool isChanged{};
        eastl::string preview{ MKT_LOC( layers == 0 ? "navigation_layers_none" : "navigation_layers_all" ) };

        if ( layers != 0 && layers != scene::kAllLayers ) {
            preview = string::Format( fmt::runtime( MKT_LOC( "navigation_layers_some" ).c_str() ), std::popcount( layers ) );
        }

        const bool isOpen{ ImGui::BeginCombo( PropertyLabel( MKT_LOC( "navigation_layers" ) ).c_str(), preview.c_str() ) };

        if ( !isOpen ) {
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "navigation_layers_help" ).c_str() );
            return false;
        }

        if ( ImGui::Selectable( MKT_LOC( "navigation_layers_all" ).c_str(), layers == scene::kAllLayers, ImGuiSelectableFlags_NoAutoClosePopups ) ) {
            layers = scene::kAllLayers;
            isChanged = true;
        }

        if ( ImGui::Selectable( MKT_LOC( "navigation_layers_none" ).c_str(), layers == 0, ImGuiSelectableFlags_NoAutoClosePopups ) ) {
            layers = 0;
            isChanged = true;
        }

        ImGui::Separator();

        for ( core::u32 layer{}; layer < scene::kLayerCount; ++layer ) {
            if ( table.mLayers[layer].empty() ) {
                continue;
            }

            const auto bit{ core::u32{ 1 } << layer };
            bool isOn{ ( layers & bit ) != 0 };
            ImGui::PushID( static_cast<int>( layer ) );

            if ( imgui::widget::CheckBox( table.mLayers[layer], isOn ) ) {
                layers ^= bit;
                isChanged = true;
            }

            ImGui::PopID();
        }

        ImGui::EndCombo();
        return isChanged;
    }

    static auto DrawStatus( const scene::World &world, const core::u64 actor ) -> void {
        const auto *navigation{ world.GetNavigation() };
        const auto status{ navigation ? navigation->GetStatus( actor ) : navigation::NavigationStatus{} };
        const bool isFlat{ world.GetPhysicsSettings().mDimension == physics::PhysicsDimension::e2D };

        switch ( status.mState ) {
            case navigation::NavigationState::eWaiting:
                DrawNote( MKT_LOC( "navigation_waiting" ), false );
                break;
            case navigation::NavigationState::eBuilding:
                ImGui::ProgressBar( status.mProgress, { -1.0f, 0.0f } );
                break;
            case navigation::NavigationState::eEmpty:
                DrawNote( MKT_LOC( isFlat ? "navigation_empty_flat" : "navigation_empty" ), true );
                break;
            case navigation::NavigationState::eTooLarge:
                DrawNote( MKT_LOC( "navigation_too_large" ), true );
                break;
            case navigation::NavigationState::eReady: {
                const auto *key{ world.GetSourcePath().IsEmpty() ? "navigation_ready_unsaved_scene" : status.mIsSaved ? "navigation_ready_saved" : "navigation_ready" };
                DrawNote( string::Format( fmt::runtime( MKT_LOC( key ).c_str() ), status.mTiles ), false );
                break;
            }
        }
    }

    auto NavigationInspector::DrawSurface( scene::World &world, scene::Actor &actor ) -> bool {
        auto &surface{ actor.GetComponent<scene::NavigationSurfaceComponent>() };
        bool isChanged{};
        ImGui::PushID( "NavigationSurface" );

        int area{ static_cast<int>( surface.mArea ) };
        const auto areas{ MKT_LOC( "navigation_area_level" ) + '\0' + MKT_LOC( "navigation_area_box" ) + '\0' };

        if ( ImGui::Combo( PropertyLabel( MKT_LOC( "navigation_area" ) ).c_str(), &area, areas.c_str() ) ) {
            surface.mArea = static_cast<scene::NavigationArea>( area );
            isChanged = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "navigation_area_help" ).c_str() );

        if ( surface.mArea == scene::NavigationArea::eBox ) {
            isChanged |= ImGui::DragFloat3( PropertyLabel( MKT_LOC( "navigation_size" ) ).c_str(), &surface.mSize.x, kSizeSpeed, scene::kNavigationMinSize, kMostMetres, "%.2f" );
        }

        isChanged |= DrawLayers( surface.mLayers );

        ImGui::SeparatorText( MKT_LOC( "navigation_walkers" ).c_str() );
        isChanged |= DrawMetres( "navigation_radius", surface.mRadius, kBodySpeed, scene::kNavigationMinRadius, kMostBody );
        isChanged |= DrawMetres( "navigation_height", surface.mHeight, kBodySpeed, scene::kNavigationMinHeight, kMostBody );

        // A 2D world has neither.
        if ( world.GetPhysicsSettings().mDimension != physics::PhysicsDimension::e2D ) {
            isChanged |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "navigation_slope" ) ).c_str(), &surface.mMostSlope, 0.0f, scene::kNavigationMostSlope, "%.0f\xC2\xB0", ImGuiSliderFlags_AlwaysClamp );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "navigation_slope_help" ).c_str() );
            isChanged |= DrawMetres( "navigation_step", surface.mMostStep, kBodySpeed, 0.0f, kMostBody );
        }

        const auto cells{ surface.mCellSize > 0.0f ? eastl::string{ "%.2f m" } : MKT_LOC( "navigation_cells_automatic" ) };

        if ( DrawMetres( "navigation_cells", surface.mCellSize, kBodySpeed, 0.0f, kMostBody, cells.c_str() ) ) {
            surface.mCellSize = surface.mCellSize < kLeastCells ? 0.0f : surface.mCellSize;
            isChanged = true;
        }

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_REFRESH, MKT_LOC( "navigation_build" ) ).c_str() ) ) {
            surface.RequestBuild();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "navigation_build_help" ).c_str() );
        DrawStatus( world, static_cast<core::u64>( actor.GetComponent<scene::TagComponent>().GetGuid() ) );

        if ( isChanged ) {
            surface.Sanitize();
        }

        ImGui::PopID();
        return isChanged;
    }

    auto NavigationInspector::DrawAgent( scene::World &world, scene::Actor &actor ) -> bool {
        auto &agent{ actor.GetComponent<scene::NavigationAgentComponent>() };
        const bool isFlat{ world.GetPhysicsSettings().mDimension == physics::PhysicsDimension::e2D };
        bool isChanged{};
        ImGui::PushID( "NavigationAgent" );

        isChanged |= DrawMetres( "navigation_speed", agent.mSpeed, kSizeSpeed, 0.0f, kMostMetres, "%.2f m/s" );
        isChanged |= DrawMetres( "navigation_acceleration", agent.mAcceleration, kSizeSpeed, 0.0f, kMostMetres, "%.1f m/s\xC2\xB2" );

        if ( !isFlat ) {
            isChanged |= DrawMetres( "navigation_turn_speed", agent.mTurnSpeed, kTurnSpeedSpeed, 0.0f, kMostTurnSpeed, "%.0f\xC2\xB0/s" );
        }

        isChanged |= DrawMetres( "navigation_stopping_distance", agent.mStoppingDistance, kBodySpeed, 0.0f, kMostMetres );
        isChanged |= DrawMetres( "navigation_agent_radius", agent.mRadius, kBodySpeed, scene::kNavigationMinRadius, kMostBody );
        isChanged |= DrawMetres( "navigation_agent_height", agent.mHeight, kBodySpeed, scene::kNavigationMinHeight, kMostBody );

        // A character controller knows where its feet are.
        if ( !isFlat && !actor.HasComponent<scene::CharacterControllerComponent>() ) {
            isChanged |= DrawMetres( "navigation_feet", agent.mFeet, kBodySpeed, -kMostBody, kMostBody );
        }

        isChanged |= DrawSwitchProperty( MKT_LOC( "navigation_avoids_others" ), agent.mAvoidsOthers );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "navigation_avoids_others_help" ).c_str() );

        const auto surfaces{ world.GetRegistry().view<scene::NavigationSurfaceComponent>() };

        if ( surfaces.begin() == surfaces.end() ) {
            DrawNote( MKT_LOC( "navigation_agent_no_surface" ), true );
        }
        else if ( world.IsPlaying() ) {
            if ( !agent.mIsOnSurface ) {
                DrawNote( MKT_LOC( "navigation_agent_off_surface" ), true );
            }
            else if ( agent.mHasArrived || !agent.mTarget ) {
                DrawNote( MKT_LOC( agent.mHasArrived ? "navigation_agent_arrived" : "navigation_agent_standing" ), false );
            }
            else {
                DrawNote( string::Format( fmt::runtime( MKT_LOC( "navigation_agent_walking" ).c_str() ), agent.mRemaining ), false );
            }
        }

        if ( isChanged ) {
            agent.Sanitize();
        }

        ImGui::PopID();
        return isChanged;
    }
}// namespace mikoto::editor
