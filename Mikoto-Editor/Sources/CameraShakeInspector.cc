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
#include <EASTL/optional.h>

#include <Core/String.hh>
#include <ImGui/ImGuiWidget.hh>
#include <Scene/World.hh>
#include <Text/LocalizationService.hh>

#include <Application/CameraShakeInspector.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    static constexpr core::f32 kTimeSpeed{ 0.01f };
    static constexpr core::f32 kRadiusSpeed{ 0.1f };
    static constexpr core::f32 kAmplitudeSpeed{ 0.01f };
    static constexpr core::f32 kFrequencySpeed{ 0.1f };
    static constexpr core::f32 kMaxScale{ 5.0f };
    static constexpr core::f32 kMaxFalloff{ 4.0f };
    static constexpr core::f32 kMaxRadius{ 1000.0f };
    static constexpr core::f32 kMaxTime{ 60.0f };
    static constexpr core::f32 kMaxFrequency{ 100.0f };
    static constexpr core::f32 kRemoveButtonWidth{ 24.0f };

    // A new key lands this long after the last one.
    static constexpr core::f32 kKeySpacing{ 0.1f };

    static constexpr eastl::array<core::cstr, static_cast<core::usize>( scene::CameraShakePattern::eCount )> kPatternKeys{
        "camera_shake_pattern_perlin", "camera_shake_pattern_wave", "camera_shake_pattern_keyframes" };

    // A channel set as two rows of three: amplitudes, then frequencies.
    static auto DrawChannels( core::cstr amplitudeKey, core::cstr frequencyKey, eastl::array<scene::CameraShakeChannel, scene::kCameraShakeAxes> &channels ) -> bool {
        core::float3 amplitude{ channels[0].mAmplitude, channels[1].mAmplitude, channels[2].mAmplitude };
        core::float3 frequency{ channels[0].mFrequency, channels[1].mFrequency, channels[2].mFrequency };
        bool changed{ ImGui::DragFloat3( PropertyLabel( MKT_LOC( amplitudeKey ) ).c_str(), &amplitude.x, kAmplitudeSpeed ) };
        changed |= ImGui::DragFloat3( PropertyLabel( MKT_LOC( frequencyKey ) ).c_str(), &frequency.x, kFrequencySpeed, 0.0f, kMaxFrequency );

        for ( core::u32 axis{}; axis < scene::kCameraShakeAxes; ++axis ) {
            channels[axis] = { .mAmplitude = amplitude[axis], .mFrequency = frequency[axis] };
        }

        return changed;
    }

    static auto DrawKeys( eastl::vector<scene::CameraShakeKey> &keys ) -> bool {
        bool changed{};
        eastl::optional<core::usize> removed{};
        constexpr ImGuiTableFlags flags{ ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX };

        if ( ImGui::BeginTable( "##ShakeKeys", 5, flags ) ) {
            ImGui::TableSetupColumn( MKT_LOC( "camera_shake_time" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 0.6f );
            ImGui::TableSetupColumn( MKT_LOC( "camera_shake_location" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 1.5f );
            ImGui::TableSetupColumn( MKT_LOC( "camera_shake_rotation" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 1.5f );
            ImGui::TableSetupColumn( MKT_LOC( "camera_shake_fov" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 0.6f );
            ImGui::TableSetupColumn( "##remove", ImGuiTableColumnFlags_WidthFixed, kRemoveButtonWidth );
            ImGui::TableHeadersRow();

            for ( core::usize index{}; index < keys.size(); ++index ) {
                auto &key{ keys[index] };
                ImGui::PushID( static_cast<int>( index ) );
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth( -1.0f );
                changed |= ImGui::DragFloat( "##time", &key.mTime, kTimeSpeed, 0.0f, kMaxTime, "%.2f s" );
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth( -1.0f );
                changed |= ImGui::DragFloat3( "##location", &key.mLocation.x, kAmplitudeSpeed );
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth( -1.0f );
                changed |= ImGui::DragFloat3( "##rotation", &key.mRotation.x, kAmplitudeSpeed * 10.0f );
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth( -1.0f );
                changed |= ImGui::DragFloat( "##fov", &key.mFieldOfView, kAmplitudeSpeed * 10.0f );
                ImGui::TableNextColumn();

                if ( ImGui::SmallButton( "x" ) ) {
                    removed = index;
                }

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        if ( removed ) {
            keys.erase( keys.begin() + *removed );
            changed = true;
        }

        if ( ImGui::Button( MKT_LOC( "camera_shake_add_key" ).c_str() ) ) {
            keys.push_back( { .mTime = keys.empty() ? 0.0f : keys.back().mTime + kKeySpacing } );
            changed = true;
        }

        return changed;
    }

    static auto DrawLayer( scene::CameraShakeLayer &layer, core::usize index, bool &remove ) -> bool {
        bool changed{};
        const auto pattern{ static_cast<core::usize>( layer.mPattern ) };
        const auto title{ string::Format( "{} {}: {}###ShakeLayer{}", MKT_LOC( "camera_shake_layer" ).c_str(), index + 1, MKT_LOC( kPatternKeys[pattern] ).c_str(), index ) };

        if ( !ImGui::CollapsingHeader( title.c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return false;
        }

        ImGui::PushID( static_cast<int>( index ) );

        if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( "camera_shake_pattern" ) ).c_str(), MKT_LOC( kPatternKeys[pattern] ).c_str() ) ) {
            for ( core::usize option{}; option < kPatternKeys.size(); ++option ) {
                if ( ImGui::Selectable( MKT_LOC( kPatternKeys[option] ).c_str(), option == pattern ) ) {
                    layer.mPattern = static_cast<scene::CameraShakePattern>( option );
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        if ( layer.mPattern == scene::CameraShakePattern::eKeyframes ) {
            changed |= DrawKeys( layer.mKeys );
        }
        else {
            changed |= DrawChannels( "camera_shake_location_amplitude", "camera_shake_location_frequency", layer.mLocation );
            changed |= DrawChannels( "camera_shake_rotation_amplitude", "camera_shake_rotation_frequency", layer.mRotation );
            changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "camera_shake_fov_amplitude" ) ).c_str(), &layer.mFieldOfView.mAmplitude, kAmplitudeSpeed * 10.0f );
            changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "camera_shake_fov_frequency" ) ).c_str(), &layer.mFieldOfView.mFrequency, kFrequencySpeed, 0.0f, kMaxFrequency );
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "camera_shake_axes_help" ).c_str() );
        remove = ImGui::Button( MKT_LOC( "camera_shake_remove_layer" ).c_str() );
        ImGui::PopID();
        return changed;
    }

    auto CameraShakeInspector::DrawSource( scene::CameraShakeSourceComponent &source, scene::World *world, core::u64 owner ) -> bool {
        bool changed{};
        ImGui::PushID( "CameraShakeSource" );

        // Play and Stop preview the shake in the Game view while the game runs.
        const bool running{ world != nullptr && world->IsPlaying() };
        ImGui::BeginDisabled( !running );

        if ( imgui::widget::AccentButton( MKT_LOC( "camera_shake_play" ).c_str() ) ) {
            world->GetCameraShakes().Play( source.mShake, source.mScale, owner );
        }

        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "camera_shake_stop" ).c_str() ) ) {
            world->GetCameraShakes().Stop( owner, false );
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "camera_shake_preview_help" ).c_str() );

        ImGui::SeparatorText( MKT_LOC( "camera_shake_reach" ).c_str() );
        changed |= DrawSwitchProperty( MKT_LOC( "camera_shake_play_on_start" ), source.mPlayOnStart );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "camera_shake_scale" ) ).c_str(), &source.mScale, 0.0f, kMaxScale );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "camera_shake_inner_radius" ) ).c_str(), &source.mInnerRadius, kRadiusSpeed, 0.0f, kMaxRadius, "%.1f m" );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "camera_shake_outer_radius" ) ).c_str(), &source.mOuterRadius, kRadiusSpeed, 0.0f, kMaxRadius, "%.1f m" );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "camera_shake_outer_radius_help" ).c_str() );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "camera_shake_falloff" ) ).c_str(), &source.mFalloff, 0.0f, kMaxFalloff );

        auto &shake{ source.mShake };
        ImGui::SeparatorText( MKT_LOC( "camera_shake_timing" ).c_str() );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "camera_shake_duration" ) ).c_str(), &shake.mDuration, kTimeSpeed, 0.0f, kMaxTime, "%.2f s" );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "camera_shake_duration_help" ).c_str() );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "camera_shake_blend_in" ) ).c_str(), &shake.mBlendIn, kTimeSpeed, 0.0f, kMaxTime, "%.2f s" );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "camera_shake_blend_out" ) ).c_str(), &shake.mBlendOut, kTimeSpeed, 0.0f, kMaxTime, "%.2f s" );

        ImGui::SeparatorText( MKT_LOC( "camera_shake_layers" ).c_str() );
        eastl::optional<core::usize> removed{};

        for ( core::usize index{}; index < shake.mLayers.size(); ++index ) {
            bool remove{};
            changed |= DrawLayer( shake.mLayers[index], index, remove );

            if ( remove ) {
                removed = index;
            }
        }

        if ( removed ) {
            shake.mLayers.erase( shake.mLayers.begin() + *removed );
            changed = true;
        }

        if ( ImGui::Button( MKT_LOC( "camera_shake_add_layer" ).c_str() ) ) {
            shake.mLayers.push_back( scene::MakeDefaultCameraShake().mLayers.front() );
            changed = true;
        }

        if ( changed ) {
            source.Sanitize();
        }

        ImGui::PopID();
        return changed;
    }
}// namespace mikoto::editor
