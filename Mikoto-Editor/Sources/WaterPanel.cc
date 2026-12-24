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
#include <implot.h>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/WaterInspector.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>

#include <Panels/WaterPanel.hh>

#include <Scene/Component.hh>
#include <Scene/WaterSurface.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    static constexpr ImVec2 kFirstSize{ 480.0f, 560.0f };
    static constexpr f32 kPlotHeight{ 180.0f };
    static constexpr f32 kLongestBlend{ 120.0f };// Seconds.
    static constexpr u32 kProfilePoints{ 256 };

    // The plot shows at least this much up and down, so a calm sea looks calm.
    static constexpr f32 kLowestProfile{ 1.0f };

    WaterPanel::WaterPanel( const WaterPanelCreateInfo &info )
        : Panel{ "Water", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MDI_WATER, mPanelName );
        mPanelIsVisible = false;
    }

    auto WaterPanel::DrawWaters( scene::World &world ) -> scene::Actor * {
        scene::Actor *selected{};
        bool hasWater{};

        for ( const auto [entity, water, tag]: world.GetRegistry().view<scene::WaterRenderComponent, scene::TagComponent>().each() ) {
            const auto id{ static_cast<u64>( tag.GetGuid() ) };
            auto *actor{ world.FindByID( id ) };
            const bool isSelected{ actor && actor == mEditorState->mSelectedEntity };
            hasWater = true;
            ImGui::PushID( static_cast<int>( entity ) );

            if ( ImGui::Selectable( tag.GetTag().c_str(), isSelected ) && actor ) {
                mEditorState->SelectEntity( actor );
            }

            ImGui::PopID();
            selected = isSelected ? actor : selected;
        }

        if ( !hasWater ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "water_panel_none" ).c_str() );
        }
        else if ( !selected ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "water_panel_select" ).c_str() );
        }

        return selected;
    }

    auto WaterPanel::DrawStates( scene::Actor &water ) -> void {
        if ( !water.HasComponent<scene::WaterSimulationComponent>() ) {
            return;
        }

        auto &simulation{ water.GetComponent<scene::WaterSimulationComponent>() };
        ImGui::SeparatorText( MKT_LOC( "sea_states" ).c_str() );
        DrawFloatProperty( MKT_LOC( "sea_state_blend_seconds" ), &mBlendSeconds, { 0.0f, kLongestBlend }, "%.1f s", true );
        WaterInspector::DrawSeaStates( simulation, mBlendSeconds );

        if ( const auto &blend{ simulation.GetBlend() } ) {
            ImGui::ProgressBar( blend->GetShare(), { -1.0f, 0.0f } );
        }
    }

    auto WaterPanel::DrawProfile( const scene::World &world, const scene::Actor &water ) -> void {
        const auto &surface{ water.GetComponent<scene::WaterRenderComponent>() };

        if ( surface.GetShape() != scene::WaterShape::ePlane || !water.HasComponent<scene::WaterSimulationComponent>() ) {
            return;
        }

        ImGui::SeparatorText( MKT_LOC( "water_profile" ).c_str() );
        const auto &simulation{ water.GetComponent<scene::WaterSimulationComponent>() };
        const auto &matrix{ water.GetComponent<scene::TransformComponent>().GetWorldTransform() };
        const auto size{ surface.GetPlaneDimensions() };
        const f32 angle{ glm::radians( simulation.GetCurrentSettings().mWindDirection ) };
        const float3 middle{ matrix * float4{ size.x * .5f, 0.0f, size.y * .5f, 1.0f } };
        const auto along{ glm::normalize( float3{ matrix * float4{ glm::cos( angle ), 0.0f, glm::sin( angle ), 0.0f } } ) };
        f32 highest{ kLowestProfile };

        mDistances.clear();
        mHeights.clear();

        for ( u32 point{}; point < kProfilePoints; ++point ) {
            const f32 distance{ mProfileLength * ( static_cast<f32>( point ) / static_cast<f32>( kProfilePoints - 1 ) - .5f ) };

            if ( const auto sample{ scene::SampleWater( world, water.Get(), middle + along * distance ) } ) {
                mDistances.push_back( distance );
                mHeights.push_back( sample->mPoint.y - middle.y );
                highest = glm::max( highest, glm::abs( mHeights.back() ) );
            }
        }

        DrawFloatProperty( MKT_LOC( "water_profile_length" ), &mProfileLength, { 10.0f, 2000.0f }, "%.0f m", true );

        if ( ImPlot::BeginPlot( "##WaterProfile", { -1.0f, kPlotHeight }, ImPlotFlags_NoLegend ) ) {
            ImPlot::SetupAxes( MKT_LOC( "water_profile_along" ).c_str(), MKT_LOC( "water_profile_height" ).c_str() );
            ImPlot::SetupAxesLimits( -mProfileLength * .5f, mProfileLength * .5f, -highest, highest, ImPlotCond_Always );
            ImPlot::PlotLine( "##Height", mDistances.data(), mHeights.data(), static_cast<int>( mHeights.size() ) );
            ImPlot::EndPlot();
        }

        ImGui::Text( "%s: %.2f m", MKT_LOC( "water_wave_height" ).c_str(), simulation.GetWaveHeight() );
    }

    auto WaterPanel::OnRender( float ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) || !mEditorState->mActiveScene ) {
            ImGui::End();
            return;
        }

        auto &world{ *mEditorState->mActiveScene };

        if ( auto *water{ DrawWaters( world ) } ) {
            // One undo step for each finished edit, for the water it was made on.
            const auto capture{ [&]() -> eastl::optional<ActorSnapshot> {
                return mUndoActor != 0 && world.FindByID( mUndoActor ) ? eastl::optional{ CaptureActors( world, eastl::span<const u64>{ &mUndoActor, 1 } ) } : eastl::nullopt;
            } };

            if ( const auto id{ static_cast<u64>( water->GetComponent<scene::TagComponent>().GetGuid() ) }; mUndoActor != id ) {
                mUndoActor = id;
                mUndoGesture = {};
            }

            mUndoGesture.Begin( mEditorState->mUndo, capture );
            DrawStates( *water );
            WaterInspector::DrawDebugView( water->GetComponent<scene::WaterRenderComponent>() );
            DrawProfile( world, *water );
            mUndoGesture.End( mEditorState->mUndo, capture, [&]( ActorSnapshot before, ActorSnapshot after ) {
                mEditorState->mUndo.Push( *mEditorState, MKT_LOC( "undo_edit_water" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
            } );
        }

        ImGui::End();
    }
}// namespace mikoto::editor
