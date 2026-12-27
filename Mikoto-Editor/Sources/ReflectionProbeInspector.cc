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

#include <EASTL/array.h>

#include <Core/String.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <Text/LocalizationService.hh>

#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ReflectionProbes/ReflectionProbeWorld.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/ReflectionProbeComponent.hh>
#include <Scene/World.hh>

#include <Application/PropertyWidgets.hh>
#include <Application/ReflectionProbeInspector.hh>

namespace mikoto::editor {

    static constexpr core::f32 kSizeSpeed{ 0.05f };
    static constexpr core::f32 kPlaneSpeed{ 0.01f };
    static constexpr core::f32 kMaxDistance{ 100'000.0f };
    static constexpr core::f32 kMaxIntensity{ 16.0f };
    static constexpr core::i32 kPrioritySpeed{ 1 };
    static constexpr ImVec4 kBakeWarningColor{ 1.0f, 0.72f, 0.3f, 1.0f };

    static constexpr eastl::array<const char *, 2> kShapeKeys{ "reflection_probe_shape_box", "reflection_probe_shape_sphere" };
    static constexpr eastl::array<const char *, 2> kModeKeys{ "reflection_probe_mode_baked", "reflection_probe_mode_realtime" };
    static constexpr eastl::array<const char *, 3> kRefreshKeys{ "reflection_probe_refresh_on_load", "reflection_probe_refresh_every_frame",
        "reflection_probe_refresh_via_script" };
    static constexpr eastl::array<const char *, 3> kTimeSlicingKeys{ "reflection_probe_time_slicing_individual_faces",
        "reflection_probe_time_slicing_refilter_each_face", "reflection_probe_time_slicing_none" };
    static constexpr eastl::array<const char *, 3> kResolutionLabels{ "128", "256", "512" };

    // A combo over an enum whose values are the indices of @p labels; @p localized looks the labels up.
    template<typename Enum, core::usize Count>
    static auto DrawEnumCombo( const char *key, Enum &value, const eastl::array<const char *, Count> &labels, bool localized = true ) -> bool {
        const auto label = [&]( core::usize index ) {
            return localized ? MKT_LOC( labels[index] ) : eastl::string{ labels[index] };
        };

        bool changed{};
        const auto current{ static_cast<core::usize>( value ) };

        if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( key ) ).c_str(), label( current ).c_str() ) ) {
            for ( core::usize index{}; index < Count; ++index ) {
                if ( ImGui::Selectable( label( index ).c_str(), index == current ) ) {
                    changed = index != current;
                    value = static_cast<Enum>( index );
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    // Whether a baked probe has its file, and the buttons that make it: for this one, or for all the
    // scene's.
    static auto DrawBake( scene::World &world, scene::ReflectionProbeComponent &probe, core::u64 id ) -> void {
        const auto *probes{ world.GetRenderState()->FindReflectionProbes() };
        const auto state{ probes ? probes->GetBakeState( id ) : renderer::ReflectionProbeBakeState::eMissing };
        const bool saved{ !world.GetSourcePath().IsEmpty() };

        ImGui::BeginDisabled( !saved || state == renderer::ReflectionProbeBakeState::eBaking );

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_SAVE, MKT_LOC( "reflection_probe_bake" ) ).c_str() ) ) {
            probe.RequestBake();
        }

        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled( !saved );

        if ( ImGui::Button( MKT_LOC( "reflection_probe_bake_all" ).c_str() ) ) {
            for ( auto [entity, other]: world.GetRegistry().view<scene::ReflectionProbeComponent>().each() ) {
                if ( other.mMode == scene::ReflectionProbeMode::eBaked ) {
                    other.RequestBake();
                }
            }
        }

        ImGui::EndDisabled();

        const auto line = []( const char *key, bool warning ) {
            ImGui::PushStyleColor( ImGuiCol_Text, warning ? kBakeWarningColor : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
            ImGui::TextWrapped( "%s", ( warning ? string::Format( "{} {}", ICON_MD_WARNING, MKT_LOC( key ) ) : MKT_LOC( key ) ).c_str() );
            ImGui::PopStyleColor();
        };

        if ( !saved ) {
            line( "reflection_probe_bake_unsaved_scene", true );
            return;
        }

        switch ( state ) {
            case renderer::ReflectionProbeBakeState::eMissing: line( "reflection_probe_bake_missing", true ); break;
            case renderer::ReflectionProbeBakeState::eOutOfDate: line( "reflection_probe_bake_out_of_date", true ); break;
            case renderer::ReflectionProbeBakeState::eBaking: line( "reflection_probe_bake_running", false ); break;
            case renderer::ReflectionProbeBakeState::eSaved: line( "reflection_probe_bake_saved", false ); break;
        }
    }

    auto ReflectionProbeInspector::DrawReflectionProbe( scene::World &world, scene::Actor &actor ) -> bool {
        auto &probe{ actor.GetComponent<scene::ReflectionProbeComponent>() };
        bool changed{};
        ImGui::PushID( "ReflectionProbe" );

        changed |= DrawEnumCombo( "reflection_probe_shape", probe.mShape, kShapeKeys );
        const bool sphere{ probe.mShape == scene::ReflectionProbeShape::eSphere };

        // The proxy is what reflections project onto; the influence, which pixels use the probe.
        if ( sphere ) {
            changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "reflection_probe_proxy_radius" ) ).c_str(), &probe.mProxyRadius, kSizeSpeed, scene::kReflectionProbeMinSize, kMaxDistance );
            changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "reflection_probe_influence_radius" ) ).c_str(), &probe.mInfluenceRadius, kSizeSpeed, scene::kReflectionProbeMinSize, kMaxDistance );
        }
        else {
            changed |= ImGui::DragFloat3( PropertyLabel( MKT_LOC( "reflection_probe_proxy_size" ) ).c_str(), &probe.mProxySize.x, kSizeSpeed, scene::kReflectionProbeMinSize, kMaxDistance );
            changed |= ImGui::DragFloat3( PropertyLabel( MKT_LOC( "reflection_probe_influence_size" ) ).c_str(), &probe.mInfluenceSize.x, kSizeSpeed, scene::kReflectionProbeMinSize, kMaxDistance );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "reflection_probe_volumes_help" ).c_str() );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "reflection_probe_blend_distance" ) ).c_str(), &probe.mBlendDistance, kSizeSpeed, 0.0f, kMaxDistance );
        changed |= DrawSwitchProperty( MKT_LOC( "reflection_probe_box_projection" ), probe.mBoxProjection );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "reflection_probe_box_projection_help" ).c_str() );

        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "reflection_probe_intensity" ) ).c_str(), &probe.mIntensity, 0.0f, kMaxIntensity );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "sky_visibility" ) ).c_str(), &probe.mSkyVisibility, 0.0f, 1.0f );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "sky_visibility_help" ).c_str() );
        changed |= ImGui::DragInt( PropertyLabel( MKT_LOC( "reflection_probe_priority" ) ).c_str(), &probe.mPriority, kPrioritySpeed );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "reflection_probe_priority_help" ).c_str() );

        ImGui::SeparatorText( MKT_LOC( "reflection_probe_capture" ).c_str() );
        changed |= DrawEnumCombo( "reflection_probe_mode", probe.mMode, kModeKeys );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "reflection_probe_mode_help" ).c_str() );

        if ( probe.mMode == scene::ReflectionProbeMode::eRealtime ) {
            changed |= DrawEnumCombo( "reflection_probe_refresh", probe.mRefresh, kRefreshKeys );
            changed |= DrawEnumCombo( "reflection_probe_time_slicing", probe.mTimeSlicing, kTimeSlicingKeys );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "reflection_probe_time_slicing_help" ).c_str() );
        }

        changed |= DrawEnumCombo( "reflection_probe_resolution", probe.mResolution, kResolutionLabels, false );
        changed |= ImGui::DragFloat3( PropertyLabel( MKT_LOC( "reflection_probe_capture_offset" ) ).c_str(), &probe.mCaptureOffset.x, kSizeSpeed );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "reflection_probe_near_plane" ) ).c_str(), &probe.mNearPlane, kPlaneSpeed, scene::kReflectionProbeMinSize, kMaxDistance );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "reflection_probe_far_plane" ) ).c_str(), &probe.mFarPlane, kSizeSpeed, scene::kReflectionProbeMinSize, kMaxDistance );

        if ( probe.mMode == scene::ReflectionProbeMode::eBaked ) {
            DrawBake( world, probe, static_cast<core::u64>( actor.GetComponent<scene::TagComponent>().GetGuid() ) );
        }
        else if ( ImGui::Button( string::Format( "{} {}", ICON_MD_CAMERA, MKT_LOC( "reflection_probe_capture_now" ) ).c_str() ) ) {
            probe.RequestCapture();
        }

        if ( changed ) {
            probe.Sanitize();
        }

        ImGui::PopID();
        return changed;
    }
}// namespace mikoto::editor
