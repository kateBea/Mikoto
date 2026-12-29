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
#include <EASTL/array.h>

#include <imgui.h>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>

#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/LensPicture.hh>
#include <Application/SettingsForm.hh>
#include <Application/SettingsUndo.hh>

#include <Panels/EditorCameraPanel.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::scene;

    static constexpr f32 kFarthest{ 1000000.0f };
    static constexpr f32 kSmallestGap{ 0.01f }; /**< between the near and the far plane */
    static constexpr f32 kSteepestPitch{ 89.0f };

    static constexpr SettingRange kSpeedRange{
        .mMinimum = SceneCamera::kSlowestMovement,
        .mMaximum = SceneCamera::kFastestMovement,
        .mFormat = "%.2f u/s",
        .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic,
    };
    static constexpr SettingRange kSensitivityRange{
        .mMinimum = 0.1f,
        .mMaximum = 500.0f,
        .mFormat = "%.1f",
        .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic,
    };
    static constexpr SettingRange kSmoothRange{
        .mMaximum = 2.0f,
        .mFormat = "%.3f s",
    };

    // A key as a small plate with what it does beside it.
    struct KeyHint {
        cstr mKey{};
        cstr mActionKey{};
        bool mIsLocalized{};
    };

    static constexpr eastl::array kFlyKeys{
        KeyHint{ "camera_key_right_mouse", "camera_does_look", true },
        KeyHint{ "camera_key_right_mouse_wheel", "camera_does_speed", true },
        KeyHint{ "W A S D", "camera_does_move" },
        KeyHint{ "Q E", "camera_does_height" },
        KeyHint{ "Z C X", "camera_does_roll" },
    };
    static constexpr eastl::array kOrbitKeys{
        KeyHint{ "camera_key_right_mouse", "camera_does_orbit", true },
        KeyHint{ "camera_key_right_mouse_wheel", "camera_does_speed", true },
        KeyHint{ "W S", "camera_does_distance" },
        KeyHint{ "A D Q E", "camera_does_pan" },
        KeyHint{ "Z C X", "camera_does_roll" },
    };

    // One below the other, with what they do in a column of its own.
    static auto DrawKeys( const eastl::span<const KeyHint> hints ) -> void {
        const auto &style{ ImGui::GetStyle() };
        const auto getName{ []( const KeyHint &hint ) { return hint.mIsLocalized ? MKT_LOC( hint.mKey ).c_str() : hint.mKey; } };
        auto *draw{ ImGui::GetWindowDrawList() };
        f32 widest{};

        for ( const auto &hint: hints ) {
            widest = glm::max( widest, ImGui::CalcTextSize( getName( hint ) ).x + style.FramePadding.x * 2.0f );
        }

        ImGui::Spacing();

        for ( const auto &hint: hints ) {
            const cstr key{ getName( hint ) };
            const auto &action{ MKT_LOC( hint.mActionKey ) };
            const auto minimum{ ImGui::GetCursorScreenPos() };
            const auto textTop{ minimum.y + style.FramePadding.y * 0.5f };
            const ImVec2 maximum{ minimum.x + ImGui::CalcTextSize( key ).x + style.FramePadding.x * 2.0f, minimum.y + ImGui::GetTextLineHeight() + style.FramePadding.y };
            const auto actionLeft{ minimum.x + widest + style.ItemSpacing.x };
            draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_FrameBg ), style.FrameRounding );
            draw->AddText( { minimum.x + style.FramePadding.x, textTop }, ImGui::GetColorU32( ImGuiCol_Text ), key );
            draw->AddText( { actionLeft, textTop }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), action.c_str() );
            ImGui::Dummy( { actionLeft - minimum.x + ImGui::CalcTextSize( action.c_str() ).x, maximum.y - minimum.y } );
        }
    }

    EditorCameraPanel::EditorCameraPanel( const EditorCameraPanelCreateInfo &info )
        // The name stays what it was, since the saved layouts know the panel by it.
        : Panel{ "Settings", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_VIDEOCAM, mPanelName );
    }

    // The editor's own camera, also while Play looks through one of the scene's.
    auto EditorCameraPanel::GetCamera() const -> SceneCamera & {
        return *mEditorState->mEditorCamera;
    }

    auto EditorCameraPanel::OnRender( const float ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mPanelIsVisible || !mEditorState ) {
            return;
        }

        const auto capture{ [this]() -> eastl::optional<eastl::string> { return CaptureProjectSettings( *mEditorState ); } };

        if ( imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            mUndoGesture.Begin( mEditorState->mUndo, capture );

            if ( mEditorState->mEditorCamera ) {
                ImGui::BeginDisabled( mEditorState->mRuntimeActive );
                DrawHeader();
                DrawLens();
                DrawNavigation();
                DrawView();
                DrawDisplay();
                ImGui::EndDisabled();
            }
            else {
                ImGui::TextDisabled( "%s", MKT_LOC( "settings_editor_camera_is_unavailable" ).c_str() );
            }

            mUndoGesture.End( mEditorState->mUndo, capture, [this]( eastl::string before, eastl::string after ) {
                RecordProjectSettings( *mEditorState, eastl::move( before ), eastl::move( after ) );
            } );
        }

        ImGui::End();
    }

    // How the camera moves, and a way back to the standard values.
    auto EditorCameraPanel::DrawHeader() -> void {
        auto &camera{ GetCamera() };
        const auto &style{ ImGui::GetStyle() };

        {
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };
            const auto buttonSize{ ImGui::GetFrameHeight() };
            const auto &help{ MKT_LOC( "settings_fly_turns_at_the_camera_position_orbit_moves_around_a" ) };

            // In the order of CameraNavigationMode.
            const eastl::array modes{
                imgui::widget::Segment{ .mName = MKT_LOC( "settings_fly" ).c_str(), .mHelp = help.c_str(), .mDrawHelp = [] { DrawKeys( kFlyKeys ); } },
                imgui::widget::Segment{ .mName = MKT_LOC( "camera_orbit" ).c_str(), .mHelp = help.c_str(), .mDrawHelp = [] { DrawKeys( kOrbitKeys ); } },
            };
            auto mode{ static_cast<usize>( camera.GetNavigationMode() ) };

            if ( imgui::widget::SegmentedControl( "Modes", modes, mode ) ) {
                camera.SetNavigationMode( static_cast<CameraNavigationMode>( mode ) );
            }

            // What it means, where there is room.
            const auto &note{ MKT_LOC( camera.GetNavigationMode() == CameraNavigationMode::eOrbit ? "camera_orbit_note" : "camera_fly_note" ) };
            ImGui::SameLine();
            const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonSize };

            if ( ImGui::GetCursorPosX() + ImGui::CalcTextSize( note.c_str() ).x + style.ItemSpacing.x < end ) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled( "%s", note.c_str() );
                ImGui::SameLine();
            }

            ImGui::SetCursorPosX( glm::max( end, ImGui::GetCursorPosX() ) );

            if ( imgui::widget::IconButton( "Reset", ICON_MD_REPLAY, { buttonSize, buttonSize } ) ) {
                camera.ResetSettings();
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "settings_reset_navigation_and_lens_values_while_keeping_your_current_viewpoint" ) );
    }

    auto EditorCameraPanel::DrawNavigation() -> void {
        if ( !imgui::widget::Section( "settings_navigation", true ) ) {
            return;
        }

        auto &camera{ GetCamera() };

        if ( camera.GetNavigationMode() == CameraNavigationMode::eOrbit ) {
            DrawOrbit();
        }

        SettingsForm form{};
        form.BeginPage( "settings_navigation" );
        auto speed{ camera.GetMovementSpeed() };
        auto sensitivity{ camera.GetRotationSpeed() };
        auto smoothTime{ camera.GetSmoothTime() };
        bool canPitch{ camera.WantsXAxisRotation() };
        bool canYaw{ camera.WantsYAxisRotation() };

        if ( form.Slider( "settings_move_speed", speed, SceneCamera::kStandardMovementSpeed, kSpeedRange, "settings_world_units_per_second_hold_right_mouse_in_the_scene" ) ) {
            camera.SetMovementSpeed( speed );
        }

        if ( form.Slider( "settings_look_sensitivity", sensitivity, SceneCamera::kStandardRotationSpeed, kSensitivityRange,
                 "settings_higher_values_turn_the_camera_farther_for_the_same_mouse" ) ) {
            camera.SetRotationSpeed( sensitivity );
        }

        if ( form.Slider( "settings_smoothing", smoothTime, SceneCamera::kStandardSmoothTime, kSmoothRange,
                 "settings_approximate_response_time_for_movement_and_rotation_higher_is_softer" ) ) {
            camera.SetSmoothTime( smoothTime );
        }

        if ( form.Switch( "settings_allow_up_down", canPitch, true ) ) {
            camera.WantRotation( canPitch, canYaw );
        }

        if ( form.Switch( "settings_allow_left_right", canYaw, true ) ) {
            camera.WantRotation( canPitch, canYaw );
        }
    }

    auto EditorCameraPanel::DrawOrbit() -> void {
        auto &camera{ GetCamera() };
        SettingsForm form{};
        form.BeginPage( "camera_orbit" );

        auto pivot{ camera.GetOrbitTarget() };
        auto distance{ camera.GetOrbitDistance() };

        if ( form.Row( "settings_orbit_pivot", true, "settings_world_space_point_to_orbit_editing_it_aims_at_the", [&] {
                 return ImGui::DragFloat3( "##Value", glm::value_ptr( pivot ), 0.1f, -kFarthest, kFarthest, "%.2f", ImGuiSliderFlags_AlwaysClamp );
             }, [] {} ) ) {
            camera.LookAt( camera.GetPosition(), pivot );
        }

        if ( form.Row( "settings_pivot_distance", true, "settings_choose_the_pivot_along_the_current_view_ray_use_w", [&] {
                 return ImGui::DragFloat( "##Value", &distance, 0.1f, 0.01f, kFarthest, "%.2f u", ImGuiSliderFlags_AlwaysClamp );
             }, [] {} ) ) {
            camera.SetOrbitDistance( distance );
        }

        const SettingsForm::Enabled hasSelection{ form, mEditorState->mSelectedEntity != nullptr };

        if ( form.Action( "settings_focus_selection", "settings_use_selected_entity", "settings_aim_at_the_selected_entity_s_world_origin_and_orbit" ) ) {
            mEditorState->ValidateSelection();

            if ( const auto *selected{ mEditorState->mSelectedEntity } ) {
                camera.LookAt( camera.GetPosition(), float3{ selected->GetComponent<TransformComponent>().GetWorldTransform()[3] } );
            }
        }
    }

    auto EditorCameraPanel::DrawPictureChoice() -> void {
        // In the order of LensPicture.
        static constexpr eastl::array kNames{ "camera_picture_viewfinder", "camera_picture_from_above", "camera_picture_focal_lengths", "camera_picture_none" };
        static_assert( kNames.size() == static_cast<usize>( LensPicture::eCount ) );
        static constexpr f32 kInset{ 2.0f };

        auto &picture{ mEditorState->mViewSettings.mLensPicture };
        const auto barMaximum{ ImGui::GetItemRectMax() };
        const auto barTop{ ImGui::GetItemRectMin().y };
        const auto padding{ ImGui::GetStyle().FramePadding };
        f32 width{};

        for ( const auto *name: kNames ) {
            width = glm::max( width, ImGui::CalcTextSize( MKT_LOC( name ).c_str() ).x );
        }

        // Lower than the bar that it lies on, with room for the arrow.
        const imgui::ImGuiScopedStyleVar inset{ ImGuiStyleVar_FramePadding, ImVec2{ padding.x, glm::max( padding.y - kInset, 0.0f ) } };
        width += padding.x * 2.0f + ImGui::GetFontSize() * 1.3f;
        ImGui::SameLine();
        ImGui::SetCursorScreenPos( { barMaximum.x - kInset - width, barTop + kInset } );
        ImGui::SetNextItemWidth( width );

        if ( imgui::widget::BeginDropdown( "##LensPicture", MKT_LOC( kNames[static_cast<usize>( picture )] ).c_str() ) ) {
            for ( usize index{}; index < kNames.size(); ++index ) {
                ImGui::PushID( kNames[index] );

                if ( ImGui::Selectable( MKT_LOC( kNames[index] ).c_str(), index == static_cast<usize>( picture ) ) ) {
                    picture = static_cast<LensPicture>( index );
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }
    }

    auto EditorCameraPanel::DrawLens() -> void {
        ImGui::Spacing();
        const bool isOpen{ imgui::widget::Header( "settings_lens", MKT_LOC( "settings_lens" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap ) };
        DrawPictureChoice();

        if ( !isOpen ) {
            return;
        }

        auto &camera{ GetCamera() };
        const auto turned{ DrawLensPicture( mEditorState->mViewSettings.mLensPicture, {
            .mIsPerspective = camera.GetProjectionType() == ProjectionType::ePerspective,
            .mFieldOfView = camera.GetFOV(),
            .mHeight = camera.GetOrthographicHeight(),
        } ) };

        if ( turned ) {
            camera.SetFieldOfView( *turned );
        }

        SettingsForm form{};
        form.BeginPage( "settings_lens" );
        const eastl::array projections{
            imgui::widget::Segment{ .mName = MKT_LOC( "camera_perspective" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "camera_orthographic" ).c_str() },
        };
        usize projection{ camera.GetProjectionType() == ProjectionType::ePerspective ? 0u : 1u };

        if ( form.Segments( "settings_projection", projections, projection, 0 ) ) {
            camera.SetProjectionType( projection == 0 ? ProjectionType::ePerspective : ProjectionType::eOrthographic );
        }

        if ( projection == 0 ) {
            const SettingRange range{
                .mMinimum = kFieldOfViewRange.x,
                .mMaximum = kFieldOfViewRange.y,
                .mFormat = "%.0f°",
            };
            auto fieldOfView{ camera.GetFOV() };

            if ( form.Slider( "settings_field_of_view", fieldOfView, SceneCamera::kStandardFieldOfView, range,
                     "settings_vertical_viewing_angle_wider_angles_show_more_of_the_scene" ) ) {
                camera.SetFieldOfView( fieldOfView );
            }
        }
        else {
            const SettingRange range{
                .mMinimum = 0.01f,
                .mMaximum = 10000.0f,
                .mFormat = "%.2f u",
                .mFlags = ImGuiSliderFlags_Logarithmic,
            };
            auto height{ camera.GetOrthographicHeight() };

            if ( form.Slider( "settings_view_height", height, SceneCamera::kStandardOrthographicHeight, range,
                     "settings_visible_height_in_world_units_smaller_values_zoom_in_width" ) ) {
                camera.SetOrthographicHeight( glm::clamp( height, 0.01f, kFarthest ) );
            }
        }

        // Dragged, not slid: what fits is anything between a millimetre and a million units.
        auto nearPlane{ camera.GetNearPlane() };
        auto farPlane{ camera.GetFarPlane() };

        if ( form.Row( "settings_near_clip", nearPlane == SceneCamera::kStandardNearPlane, "settings_closest_visible_distance_keeping_this_reasonably_large_improves_depth_precision", [&] {
                 return ImGui::DragFloat( "##Value", &nearPlane, 0.01f, 0.001f, farPlane - kSmallestGap, "%.3f", ImGuiSliderFlags_AlwaysClamp );
             }, [&] { nearPlane = glm::min( SceneCamera::kStandardNearPlane, farPlane - kSmallestGap ); } ) ) {
            camera.SetClipPlanes( nearPlane, farPlane );
        }

        if ( form.Row( "settings_far_clip", farPlane == SceneCamera::kStandardFarPlane, "settings_farthest_visible_distance_must_be_greater_than_the_near_clip", [&] {
                 return ImGui::DragFloat( "##Value", &farPlane, 1.0f, nearPlane + kSmallestGap, kFarthest, "%.2f", ImGuiSliderFlags_AlwaysClamp );
             }, [&] { farPlane = glm::max( SceneCamera::kStandardFarPlane, nearPlane + kSmallestGap ); } ) ) {
            camera.SetClipPlanes( nearPlane, farPlane );
        }
    }

    auto EditorCameraPanel::DrawView() -> void {
        if ( !imgui::widget::Section( "settings_view", true ) ) {
            return;
        }

        auto &camera{ GetCamera() };
        auto position{ camera.GetPosition() };
        auto direction{ camera.GetTargetForward() };
        auto yaw{ glm::degrees( glm::atan2( direction.x, -direction.z ) ) };
        auto pitch{ glm::degrees( glm::asin( glm::clamp( direction.y, -1.0f, 1.0f ) ) ) };

        SettingsForm form{};
        form.BeginPage( "settings_view" );
        const bool isMoved{ form.Row( "settings_position", true, "settings_editor_camera_position_in_world_units_x_y_z", [&] {
            return ImGui::DragFloat3( "##Value", glm::value_ptr( position ), 0.1f, -kFarthest, kFarthest, "%.2f", ImGuiSliderFlags_AlwaysClamp );
        }, [] {} ) };

        const auto drawAngle{ [&]( const cstr key, f32 &angle, const f32 limit ) {
            return form.Row( key, true, nullptr, [&] {
                return ImGui::SliderFloat( "##Value", &angle, -limit, limit, "%.1f°", ImGuiSliderFlags_AlwaysClamp );
            }, [] {} );
        } };

        bool isTurned{ drawAngle( "settings_yaw", yaw, 180.0f ) };
        isTurned |= drawAngle( "settings_pitch", pitch, kSteepestPitch );

        if ( isTurned ) {
            const auto cosine{ glm::cos( glm::radians( pitch ) ) };
            direction = { glm::sin( glm::radians( yaw ) ) * cosine, glm::sin( glm::radians( pitch ) ), -glm::cos( glm::radians( yaw ) ) * cosine };

            // Around the pivot, which stays where it is.
            if ( camera.GetNavigationMode() == CameraNavigationMode::eOrbit && !isMoved ) {
                position = camera.GetOrbitTarget() - direction * camera.GetOrbitDistance();
            }
        }

        if ( isMoved || isTurned ) {
            camera.SetViewPose( position, direction );
        }

        if ( form.Action( "camera_start", "settings_reset_view", "settings_return_to_the_starting_viewpoint_lens_and_navigation_settings_are" ) ) {
            camera.ResetView();
        }
    }

    auto EditorCameraPanel::DrawDisplay() -> void {
        auto *system{ renderer::RenderSystem::GetPtr() };
        auto *context{ system ? system->GetContext() : nullptr };

        if ( !context || !imgui::widget::Section( "settings_display", true ) ) {
            return;
        }

        SettingsForm form{};
        form.BeginPage( "settings_display" );
        bool isSynchronized{ context->GetPresentMode() == renderer::rhi::PresentMode::eVSync };
        auto method{ context->GetPresentMethod() };

        if ( form.Row( "settings_vertical_sync", true, "settings_synchronize_presentation_with_the_display_refresh_rate_applies_to_the", [&] {
                 return imgui::widget::ToggleSwitch( "##Value", isSynchronized );
             }, [] {} ) ) {
            context->SetPresentMode( isSynchronized ? renderer::rhi::PresentMode::eVSync : renderer::rhi::PresentMode::eLowLatency );
        }

        // In the order of renderer::PresentMethod.
        const eastl::array methods{
            imgui::widget::Segment{ .mName = MKT_LOC( "settings_present_method_quad" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "settings_present_method_copy" ).c_str() },
        };

        auto index{ static_cast<usize>( method ) };

        if ( form.Segments( "settings_present_method", methods, index, {}, "settings_present_method_tooltip" ) ) {
            context->SetPresentMethod( static_cast<renderer::PresentMethod>( index ) );
        }
    }

}// namespace mikoto::editor
