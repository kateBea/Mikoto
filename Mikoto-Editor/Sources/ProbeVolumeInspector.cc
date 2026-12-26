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

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeWorld.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/ProbeVolumeComponent.hh>
#include <Scene/Systems/ProbeVolumeSystem.hh>
#include <Scene/World.hh>

#include <Application/ProbeVolumeInspector.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    static constexpr core::f32 kSizeSpeed{ 0.05f };
    static constexpr core::f32 kSpacingSpeed{ 0.01f };
    static constexpr core::f32 kMaxDistance{ 10'000.0f };
    static constexpr ImVec4 kWarningColor{ 1.0f, 0.72f, 0.3f, 1.0f };

    static auto DrawLine( const char *key, const bool isWarning ) -> void {
        ImGui::PushStyleColor( ImGuiCol_Text, isWarning ? kWarningColor : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextWrapped( "%s", ( isWarning ? string::Format( "{} {}", ICON_MD_WARNING, MKT_LOC( key ) ) : MKT_LOC( key ) ).c_str() );
        ImGui::PopStyleColor();
    }

    static auto DrawBake( scene::World &world, scene::ProbeVolumeComponent &volume, const core::u64 id ) -> void {
        auto *probes{ world.GetRenderState()->FindExtension<renderer::ProbeVolumeWorld>() };
        const auto state{ probes ? probes->GetState( id ) : renderer::ProbeVolumeState::eMissing };
        const bool isSaved{ !world.GetSourcePath().IsEmpty() };
        const bool canBake{ scene::ProbeVolumeSystem::CanBake() };

        ImGui::BeginDisabled( !isSaved || !canBake || state == renderer::ProbeVolumeState::eBaking );

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_LIGHT_MODE, MKT_LOC( "probe_volume_bake" ) ).c_str() ) ) {
            volume.RequestBake();
        }

        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled( !isSaved || !canBake );

        if ( ImGui::Button( MKT_LOC( "probe_volume_bake_all" ).c_str() ) ) {
            for ( auto [entity, other]: world.GetRegistry().view<scene::ProbeVolumeComponent>().each() ) {
                other.RequestBake();
            }
        }

        ImGui::EndDisabled();

        if ( !canBake ) {
            DrawLine( "probe_volume_needs_rays", true );
        }
        else if ( !isSaved ) {
            DrawLine( "probe_volume_unsaved_scene", true );
            return;
        }

        switch ( state ) {
            case renderer::ProbeVolumeState::eMissing:
                DrawLine( "probe_volume_missing", true );
                break;
            case renderer::ProbeVolumeState::eOutOfDate:
                DrawLine( "probe_volume_out_of_date", true );
                break;
            case renderer::ProbeVolumeState::eBaking: {
                const auto *bake{ probes->GetBake() };
                const bool isCurrent{ bake && bake->mRequest.mVolume == id };
                ImGui::ProgressBar( isCurrent ? bake->GetProgress() : 0.0f, { -1.0f, 0.0f } );
                break;
            }
            case renderer::ProbeVolumeState::eSaved:
                DrawLine( "probe_volume_saved", false );
                break;
        }
    }

    auto ProbeVolumeInspector::DrawProbeVolume( scene::World &world, scene::Actor &actor ) -> bool {
        auto &volume{ actor.GetComponent<scene::ProbeVolumeComponent>() };
        bool isChanged{};
        ImGui::PushID( "ProbeVolume" );

        isChanged |= ImGui::DragFloat3( PropertyLabel( MKT_LOC( "probe_volume_size" ) ).c_str(), &volume.mSize.x, kSizeSpeed, scene::kProbeVolumeMinSize, kMaxDistance );
        isChanged |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "probe_volume_spacing" ) ).c_str(), &volume.mSpacing, kSpacingSpeed, scene::kProbeVolumeMinSpacing, kMaxDistance, "%.2f m" );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "probe_volume_spacing_help" ).c_str() );

        int levels{ static_cast<int>( volume.mLevels ) };

        if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( "probe_volume_levels" ) ).c_str(), &levels, 1, static_cast<int>( scene::kProbeVolumeMaxLevels ) ) ) {
            volume.mLevels = static_cast<core::u32>( levels );
            isChanged = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "probe_volume_levels_help" ).c_str() );
        isChanged |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "probe_volume_blend" ) ).c_str(), &volume.mBlendDistance, kSpacingSpeed, 0.0f, kMaxDistance, "%.2f m" );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "probe_volume_blend_help" ).c_str() );

        DrawBake( world, volume, static_cast<core::u64>( actor.GetComponent<scene::TagComponent>().GetGuid() ) );

        if ( isChanged ) {
            volume.Sanitize();
        }

        ImGui::PopID();
        return isChanged;
    }
}// namespace mikoto::editor
