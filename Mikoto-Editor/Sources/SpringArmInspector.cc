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

#include <EASTL/optional.h>

#include <glm/common.hpp>

#include <imgui.h>

#include <Core/String.hh>
#include <ImGui/ImGuiWidget.hh>
#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/TagsAndLayers.hh>
#include <Scene/World.hh>
#include <Text/LocalizationService.hh>

#include <Application/PropertyWidgets.hh>
#include <Application/SettingsForm.hh>
#include <Application/SpringArmInspector.hh>
#include <Application/TagsAndLayersEditor.hh>
#include <Panels/HierarchyPanel.hh>

namespace mikoto::editor {

    // Hierarchy rows drag this payload: the actor's id.
    static constexpr core::f32 kClearButtonWidth{ 24.0f };

    static constexpr core::f32 kLengthSpeed{ 0.05f };
    static constexpr core::f32 kAngleSpeed{ 0.5f };
    static constexpr core::f32 kOffsetSpeed{ 0.01f };
    static constexpr core::f32 kMaxLength{ 1000.0f };
    static constexpr core::f32 kMaxOffset{ 10.0f };
    static constexpr core::f32 kMaxSpeed{ 10.0f };
    static constexpr core::f32 kMaxFollowSpeed{ 60.0f };
    static constexpr core::f32 kMaxBlendTime{ 2.0f };
    static constexpr core::f32 kMaxProbeRadius{ 2.0f };
    static constexpr core::f32 kMaxFieldOfView{ 170.0f };

    // The target: its name, a drop target for Hierarchy rows, and a clear button.
    static auto DrawTarget( core::u64 &target, const scene::World *world ) -> bool {
        const auto *actor{ world && target != 0 ? world->FindByID( target ) : nullptr };
        eastl::string text{ actor ? actor->GetComponent<scene::TagComponent>().GetTag()
                                  : MKT_LOC( target != 0 ? "spring_arm_target_missing" : "spring_arm_target_none" ) };

        bool changed{};
        ImGui::InputText( PropertyLabel( MKT_LOC( "spring_arm_target" ), kClearButtonWidth ).c_str(), text.data(), text.size() + 1, ImGuiInputTextFlags_ReadOnly );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "spring_arm_target_help" ).c_str() );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( kEntityDragPayload ) }; payload && payload->DataSize == sizeof( core::u64 ) ) {
                target = *static_cast<const core::u64 *>( payload->Data );
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::SameLine( 0.0f, 0.0f );

        if ( ImGui::Button( "x", ImVec2{ kClearButtonWidth, 0.0f } ) ) {
            changed = target != 0;
            target = 0;
        }

        return changed;
    }

    auto SpringArmInspector::DrawSpringArm( scene::SpringArmComponent &arm, const scene::World *world ) -> bool {
        bool changed{};
        ImGui::PushID( "SpringArm" );

        changed |= DrawTarget( arm.mTarget, world );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_pivot_height" ) ).c_str(), &arm.mPivotHeight, kOffsetSpeed, -kMaxOffset, kMaxOffset );

        ImGui::SeparatorText( MKT_LOC( "spring_arm_arm" ).c_str() );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_length" ) ).c_str(), &arm.mArmLength, kLengthSpeed, arm.mMinArmLength, arm.mMaxArmLength );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_min_length" ) ).c_str(), &arm.mMinArmLength, kLengthSpeed, scene::kSpringArmMinLength, kMaxLength );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_max_length" ) ).c_str(), &arm.mMaxArmLength, kLengthSpeed, scene::kSpringArmMinLength, kMaxLength );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "spring_arm_zoom_sensitivity" ) ).c_str(), &arm.mZoomSensitivity, 0.0f, kMaxSpeed );

        ImGui::SeparatorText( MKT_LOC( "spring_arm_view" ).c_str() );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_yaw" ) ).c_str(), &arm.mYaw, kAngleSpeed, -180.0f, 180.0f );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_pitch" ) ).c_str(), &arm.mPitch, kAngleSpeed, arm.mMinPitch, arm.mMaxPitch );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_min_pitch" ) ).c_str(), &arm.mMinPitch, kAngleSpeed, -scene::kSpringArmPitchLimit, scene::kSpringArmPitchLimit );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_max_pitch" ) ).c_str(), &arm.mMaxPitch, kAngleSpeed, -scene::kSpringArmPitchLimit, scene::kSpringArmPitchLimit );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_roll" ) ).c_str(), &arm.mRoll, kAngleSpeed, -scene::kSpringArmRollLimit, scene::kSpringArmRollLimit );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "spring_arm_roll_help" ).c_str() );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "spring_arm_rotation_speed" ) ).c_str(), &arm.mRotationSpeed, 0.0f, kMaxSpeed );

        ImGui::SeparatorText( MKT_LOC( "spring_arm_shoulder" ).c_str() );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_shoulder_offset" ) ).c_str(), &arm.mShoulderOffset, kOffsetSpeed, 0.0f, kMaxOffset );
        changed |= DrawSwitchProperty( MKT_LOC( "spring_arm_right_shoulder" ), arm.mRightShoulder );
        changed |= DrawSwitchProperty( MKT_LOC( "spring_arm_auto_swap" ), arm.mAutoSwapShoulder );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "spring_arm_auto_swap_help" ).c_str() );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "spring_arm_swap_time" ) ).c_str(), &arm.mShoulderSwapTime, 0.0f, kMaxBlendTime );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_height_near" ) ).c_str(), &arm.mHeightNear, kOffsetSpeed, -kMaxOffset, kMaxOffset );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_height_far" ) ).c_str(), &arm.mHeightFar, kOffsetSpeed, -kMaxOffset, kMaxOffset );

        ImGui::SeparatorText( MKT_LOC( "spring_arm_collision" ).c_str() );
        changed |= DrawSwitchProperty( MKT_LOC( "spring_arm_collision_test" ), arm.mCollision );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "spring_arm_collision_help" ).c_str() );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "spring_arm_probe_radius" ) ).c_str(), &arm.mProbeRadius, 0.0f, kMaxProbeRadius );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "spring_arm_follow_speed" ) ).c_str(), &arm.mFollowSpeed, 0.0f, kMaxFollowSpeed );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "spring_arm_follow_speed_help" ).c_str() );

        ImGui::SeparatorText( MKT_LOC( "spring_arm_aiming" ).c_str() );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_aim_length" ) ).c_str(), &arm.mAimArmLength, kLengthSpeed, scene::kSpringArmMinLength, kMaxLength );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "spring_arm_aim_shoulder" ) ).c_str(), &arm.mAimShoulderOffset, kOffsetSpeed, 0.0f, kMaxOffset );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "spring_arm_aim_fov" ) ).c_str(), &arm.mAimFieldOfView, 1.0f, kMaxFieldOfView );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "spring_arm_aim_blend" ) ).c_str(), &arm.mAimBlendTime, 0.0f, kMaxBlendTime );

        ImGui::SeparatorText( MKT_LOC( "spring_arm_lens" ).c_str() );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "spring_arm_fov" ) ).c_str(), &arm.mFieldOfView, 0.0f, kMaxFieldOfView );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "spring_arm_fov_help" ).c_str() );

        if ( changed ) {
            arm.Sanitize();
        }

        ImGui::PopID();
        return changed;
    }

    // A layer, or all of them.
    static auto DrawFadingLayer( eastl::optional<core::u32> &layer ) -> bool {
        const auto &table{ scene::ProjectTagsAndLayers::Get() };
        const auto &all{ MKT_LOC( "keep_in_view_all_layers" ) };
        bool isEdited{};

        if ( !imgui::widget::BeginDropdown( "##Value", layer ? table.mLayers[*layer].c_str() : all.c_str() ) ) {
            return false;
        }

        if ( ImGui::Selectable( all.c_str(), !layer ) ) {
            isEdited = layer.has_value();
            layer.reset();
        }

        if ( const auto picked{ DrawLayerChoices( layer.value_or( scene::kLayerCount ) ) } ) {
            layer = picked;
            isEdited = true;
        }

        ImGui::EndCombo();
        return isEdited;
    }

    auto SpringArmInspector::DrawKeepInView( scene::KeepInViewComponent &keep ) -> void {
        static constexpr SettingRange kHeightRange{ .mMinimum = 0.0f, .mMaximum = 3.0f, .mFormat = "%.2f m", .mFlags = ImGuiSliderFlags_None };
        static constexpr SettingRange kRadiusRange{ .mMinimum = 0.0f, .mMaximum = 3.0f, .mFormat = "%.2f m", .mFlags = ImGuiSliderFlags_None };
        static constexpr SettingRange kPartRange{};
        static constexpr SettingRange kSecondsRange{ .mMinimum = 0.0f, .mMaximum = 2.0f, .mFormat = "%.2f s", .mFlags = ImGuiSliderFlags_None };
        const scene::KeepInViewComponent standard{};

        SettingsForm form{};
        form.BeginPage( "inspector_keep_in_view" );
        ( void )form.Slider( "keep_in_view_height", keep.mHeight, standard.mHeight, kHeightRange, "keep_in_view_height_help" );
        ( void )form.Slider( "keep_in_view_radius", keep.mRadius, standard.mRadius, kRadiusRange, "keep_in_view_radius_help" );
        ( void )form.Slider( "keep_in_view_remaining", keep.mRemaining, standard.mRemaining, kPartRange, "keep_in_view_remaining_help" );
        ( void )form.Slider( "keep_in_view_seconds", keep.mFadeSeconds, standard.mFadeSeconds, kSecondsRange );
        ( void )form.Row( "keep_in_view_layer", !keep.mLayer, "keep_in_view_layer_help", [&] { return DrawFadingLayer( keep.mLayer ); }, [&] { keep.mLayer.reset(); } );
        keep.mRadius = glm::max( keep.mRadius, 0.0f );
        keep.mFadeSeconds = glm::max( keep.mFadeSeconds, 0.0f );
        form.Note( MKT_LOC( "keep_in_view_help" ) );
    }
}// namespace mikoto::editor
