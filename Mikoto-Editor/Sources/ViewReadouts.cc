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

#include <cmath>
#include <iterator>
#include <limits>

#include <EASTL/string.h>

#include <glm/glm.hpp>
#include <glm/gtc/color_space.hpp>

#include <Application/ViewReadouts.hh>

#include <Core/String.hh>

#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Physics/PhysicsSceneBridge.hh>
#include <Physics/VehicleDebugDraw.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kPadding{ 0.6f };
    static constexpr f32 kRounding{ 0.4f };
    static constexpr f32 kDotRadius{ 0.32f };
    static constexpr f32 kFocusWidth{ 17.0f };
    static constexpr f32 kVehicleWidth{ 27.0f };
    static constexpr f32 kBarHeight{ 0.4f };
    static constexpr f32 kWheelColumn{ 2.0f };

    static constexpr f32 kQuietOpacity{ 0.65f };
    static constexpr f32 kKilometersPerHour{ 3.6f };
    static constexpr f32 kNewtonsPerKilonewton{ 1000.0f };
    static constexpr f32 kFullPercent{ 100.0f };

    // DepthOfFieldRecombine_Comp.slang shows these, with more or less of the scene's light.
    static constexpr ImU32 kBeforeColor{ IM_COL32( 63, 255, 108, 255 ) };
    static constexpr ImU32 kSharpColor{ IM_COL32( 0, 0, 0, 255 ) };
    static constexpr ImU32 kBehindColor{ IM_COL32( 63, 149, 255, 255 ) };
    static constexpr ImU32 kPlaneColor{ IM_COL32( 255, 180, 63, 255 ) };

    static auto GetInk() -> ImU32 {
        return imgui::GetColorU32( imgui::ThemeColor::eOverlayText );
    }

    static auto GetQuietInk() -> ImU32 {
        return imgui::GetColorU32( imgui::ThemeColor::eOverlayText, kQuietOpacity );
    }

    static auto ToScreenColor( const float4 &linear ) -> ImU32 {
        const auto color{ glm::convertLinearToSRGB( float3{ linear } ) };
        return ImGui::ColorConvertFloat4ToU32( { color.x, color.y, color.z, 1.0f } );
    }

    static auto FormatDistance( const f32 meters ) -> eastl::string {
        if ( std::isinf( meters ) ) {
            return "∞";
        }

        if ( meters < 1.0f ) {
            return string::Format( "{:.0f} cm", meters * 100.0f );
        }

        return meters < 100.0f ? string::Format( "{:.2f} m", meters ) : string::Format( "{:.0f} m", meters );
    }

    // Text that ends at a place.
    static auto AddTextBefore( ImDrawList &draw, const f32 right, const f32 top, const ImU32 color, const eastl::string &text ) -> void {
        draw.AddText( { right - ImGui::CalcTextSize( text.c_str() ).x, top }, color, text.c_str() );
    }

    struct ReadoutBox {
        ImVec2 mMinimum{};
        ImVec2 mMaximum{};
    };

    // At the bottom left of a view.
    static auto DrawPanel( ImDrawList &draw, const ImVec2 &minimum, const f32 bottom, const f32 width, const f32 height ) -> ReadoutBox {
        const auto unit{ ImGui::GetFontSize() };
        const auto padding{ kPadding * unit };
        const ReadoutBox panel{
            .mMinimum = { minimum.x + padding, bottom - padding - height },
            .mMaximum = { minimum.x + padding + width, bottom - padding },
        };

        draw.AddRectFilled( panel.mMinimum, panel.mMaximum, imgui::GetColorU32( imgui::ThemeColor::eOverlayBackground ), kRounding * unit );
        return panel;
    }

    // ---------------------------------------------------------------- depth of field

    static auto DrawFocusPoint( ImDrawList &draw, const renderer::FocusReading &focus, const FocusPoint &point ) -> void {
        const auto unit{ ImGui::GetFontSize() };
        const auto text{ string::Format( "{}  ·  {:.1f} px", FormatDistance( point.mDistance ), glm::abs( focus.GetBlur( point.mDistance ) ) ) };
        const auto size{ ImGui::CalcTextSize( text.c_str() ) };
        const auto padding{ kPadding * unit * 0.5f };
        const ImVec2 corner{ point.mPosition.x + unit * 1.2f, point.mPosition.y + unit * 0.8f };

        draw.AddRectFilled( { corner.x - padding, corner.y - padding }, { corner.x + size.x + padding, corner.y + size.y + padding },
            imgui::GetColorU32( imgui::ThemeColor::eOverlayBackground ), kRounding * unit );
        draw.AddText( corner, GetInk(), text.c_str() );
    }

    auto DrawFocusReadout( const eastl::optional<renderer::FocusReading> &focus, const scene::DepthOfFieldSettings &lens, const eastl::optional<FocusPoint> &point,
        const ImVec2 &minimum, const ImVec2 &maximum ) -> f32 {
        auto &draw{ *ImGui::GetWindowDrawList() };
        const auto unit{ ImGui::GetFontSize() };
        const auto line{ ImGui::GetTextLineHeightWithSpacing() };
        const auto padding{ kPadding * unit };
        const auto width{ kFocusWidth * unit };
        draw.PushClipRect( minimum, maximum, true );

        // The picture is the ordinary one then, so say why.
        if ( !focus || !focus->mIsActive ) {
            const auto text{ MKT_LOC( focus ? "focus_view_camera_off" : "focus_view_unavailable" ) };
            const auto size{ ImGui::CalcTextSize( text.c_str(), nullptr, false, width - padding * 2.0f ) };
            const auto panel{ DrawPanel( draw, minimum, maximum.y, width, size.y + padding * 2.0f ) };
            draw.AddText( nullptr, 0.0f, { panel.mMinimum.x + padding, panel.mMinimum.y + padding }, GetInk(), text.c_str(), nullptr, width - padding * 2.0f );
            draw.PopClipRect();
            return panel.mMinimum.y;
        }

        struct Row {
            cstr mName{};
            eastl::string mValue{};
        };

        const Row rows[]{
            { "focus_view_distance", FormatDistance( focus->mDistance ) },
            { "focus_view_sharp_range", string::Format( "{} – {}", FormatDistance( focus->mNearestSharp ), FormatDistance( focus->mFarthestSharp ) ) },
            { "focus_view_lens", string::Format( "{:.0f} mm  f/{:.1f}", lens.mFocalLength, lens.mAperture ) },
            { "focus_view_limit", string::Format( "{:.0f} px", focus->mLargestBlur ) },
        };

        struct Meaning {
            cstr mName{};
            ImU32 mColor{};
        };

        static constexpr Meaning kMeanings[]{
            { "focus_view_before", kBeforeColor },
            { "focus_view_sharp", kSharpColor },
            { "focus_view_behind", kBehindColor },
            { "focus_view_plane", kPlaneColor },
        };

        const auto height{ padding * 3.0f + line * static_cast<f32>( std::size( rows ) + std::size( kMeanings ) ) };
        const auto panel{ DrawPanel( draw, minimum, maximum.y, width, height ) };
        ImVec2 cursor{ panel.mMinimum.x + padding, panel.mMinimum.y + padding };

        for ( const auto &[name, value]: rows ) {
            draw.AddText( cursor, GetQuietInk(), MKT_LOC( name ).c_str() );
            AddTextBefore( draw, panel.mMaximum.x - padding, cursor.y, GetInk(), value );
            cursor.y += line;
        }

        cursor.y += padding;

        for ( const auto &[name, color]: kMeanings ) {
            const ImVec2 dot{ cursor.x + kDotRadius * unit, cursor.y + unit * 0.5f };
            draw.AddCircleFilled( dot, kDotRadius * unit, color );
            draw.AddCircle( dot, kDotRadius * unit, GetQuietInk() );
            draw.AddText( { cursor.x + unit, cursor.y }, GetInk(), MKT_LOC( name ).c_str() );
            cursor.y += line;
        }

        if ( point ) {
            DrawFocusPoint( draw, *focus, *point );
        }

        draw.PopClipRect();
        return panel.mMinimum.y;
    }

    // ---------------------------------------------------------------- vehicles

    // The selected vehicle, or the one nearest to the camera.
    static auto FindShownVehicle( const physics::PhysicsSceneBridge &physics, scene::World &world, const u64 selected, const float3 &camera ) -> entt::entity {
        if ( const auto vehicle{ physics.FindVehicle( selected ) }; vehicle != entt::null ) {
            return vehicle;
        }

        entt::entity nearest{ entt::null };
        auto shortest{ std::numeric_limits<f32>::max() };

        for ( const auto entity: physics.GetVehicles() ) {
            const auto *actor{ world.FindByHandle( entity ) };

            if ( !actor ) {
                continue;
            }

            const auto distance{ glm::distance( camera, float3{ actor->GetComponent<scene::TransformComponent>().GetWorldTransform()[3] } ) };

            if ( distance < shortest ) {
                shortest = distance;
                nearest = entity;
            }
        }

        return nearest;
    }

    // From the left, or for something that has two directions, from the middle.
    static auto DrawBar( ImDrawList &draw, const ImVec2 &corner, const f32 width, const f32 value, const bool isCentered, const ImU32 color ) -> void {
        const auto height{ kBarHeight * ImGui::GetFontSize() };
        const auto share{ glm::clamp( value, isCentered ? -1.0f : 0.0f, 1.0f ) };
        const auto start{ corner.x + ( isCentered ? width * 0.5f : 0.0f ) };
        const auto end{ start + share * ( isCentered ? width * 0.5f : width ) };
        draw.AddRectFilled( corner, { corner.x + width, corner.y + height }, imgui::GetColorU32( imgui::ThemeColor::eOverlayOutline ), height * 0.5f );
        draw.AddRectFilled( { glm::min( start, end ), corner.y }, { glm::max( start, end ), corner.y + height }, color );
    }

    static auto GetGearName( const i32 gear ) -> eastl::string {
        if ( gear == 0 ) {
            return "N";
        }

        return gear < 0 ? eastl::string{ "R" } : string::Format( "{}", gear );
    }

    // Each wheel's number at its place, so that the rows of the table can be found.
    static auto DrawWheelNumbers( ImDrawList &draw, const physics::PhysicsVehicleState &vehicle, const scene::Camera &camera, const double3 &origin,
        const ImVec2 &minimum, const ImVec2 &end ) -> void {
        const auto unit{ ImGui::GetFontSize() };

        for ( usize index{}; index < vehicle.mWheels.size(); ++index ) {
            const auto &wheel{ vehicle.mWheels[index] };
            const float3 center{ wheel.mCenter + double3{ wheel.mUp * wheel.mRadius } - origin };
            const auto clip{ camera.GetViewProjection() * float4{ center, 1.0f } };

            if ( clip.w <= 0.0f ) {
                continue;
            }

            const auto text{ string::Format( "{}", index + 1 ) };
            const auto size{ ImGui::CalcTextSize( text.c_str() ) };
            const ImVec2 point{ minimum.x + ( clip.x / clip.w * 0.5f + 0.5f ) * ( end.x - minimum.x ),
                minimum.y + ( 0.5f - clip.y / clip.w * 0.5f ) * ( end.y - minimum.y ) - unit };
            draw.AddCircleFilled( point, unit * 0.75f, imgui::GetColorU32( imgui::ThemeColor::eOverlayBackground ) );
            draw.AddCircle( point, unit * 0.75f, ToScreenColor( wheel.mIsTouching ? physics::kWheelTouchingColor : physics::kWheelInAirColor ) );
            draw.AddText( { point.x - size.x * 0.5f, point.y - size.y * 0.5f }, GetInk(), text.c_str() );
        }
    }

    static auto DrawInputs( ImDrawList &draw, const physics::PhysicsVehicleState &vehicle, const ImVec2 &corner, const f32 width ) -> void {
        struct Input {
            cstr mName{};
            f32 mValue{};
            bool mIsCentered{};
        };

        // Steering is positive to the right, as the bar goes.
        const Input inputs[]{
            { "vehicle_view_throttle", vehicle.mThrottle, true },
            { "vehicle_view_brake", vehicle.mBrake },
            { "vehicle_view_hand_brake", vehicle.mHandBrake },
            { "vehicle_view_steering", vehicle.mSteer, true },
        };

        const auto gap{ kPadding * ImGui::GetFontSize() };
        const auto column{ ( width - gap * static_cast<f32>( std::size( inputs ) - 1 ) ) / static_cast<f32>( std::size( inputs ) ) };

        for ( usize index{}; index < std::size( inputs ); ++index ) {
            const auto &[name, value, isCentered]{ inputs[index] };
            const auto left{ corner.x + static_cast<f32>( index ) * ( column + gap ) };
            draw.PushClipRect( { left, corner.y }, { left + column, corner.y + ImGui::GetTextLineHeightWithSpacing() }, true );
            draw.AddText( { left, corner.y }, GetQuietInk(), MKT_LOC( name ).c_str() );
            draw.PopClipRect();
            DrawBar( draw, { left, corner.y + ImGui::GetTextLineHeightWithSpacing() }, column, value, isCentered, imgui::GetColorU32( imgui::ThemeColor::eAccent ) );
        }
    }

    // One row for each wheel, with the numbers in the colors of what the view shows.
    static auto DrawWheelTable( ImDrawList &draw, const physics::PhysicsVehicleState &vehicle, const ImVec2 &corner, const f32 width, const usize count ) -> void {
        struct Column {
            cstr mName{};
            ImU32 mColor{};
        };

        const Column columns[]{
            { "vehicle_view_travel", GetInk() },
            { "vehicle_view_load", ToScreenColor( physics::kWheelLoadColor ) },
            { "vehicle_view_drive", ToScreenColor( physics::kWheelDriveColor ) },
            { "vehicle_view_side", ToScreenColor( physics::kWheelSideColor ) },
            { "vehicle_view_slip", GetInk() },
            { "vehicle_view_angle", GetInk() },
        };

        const auto unit{ ImGui::GetFontSize() };
        const auto line{ ImGui::GetTextLineHeightWithSpacing() };
        const auto step{ ( width - kWheelColumn * unit ) / static_cast<f32>( std::size( columns ) ) };

        const auto getRight{ [&]( const usize column ) {
            return corner.x + kWheelColumn * unit + step * static_cast<f32>( column + 1 );
        } };

        for ( usize column{}; column < std::size( columns ); ++column ) {
            AddTextBefore( draw, getRight( column ), corner.y, columns[column].mColor, MKT_LOC( columns[column].mName ) );
        }

        for ( usize index{}; index < count; ++index ) {
            const auto &wheel{ vehicle.mWheels[index] };
            const auto top{ corner.y + line * static_cast<f32>( index + 1 ) };
            const auto number{ string::Format( "{}", index + 1 ) };
            draw.AddCircleFilled( { corner.x + kDotRadius * unit, top + unit * 0.5f }, kDotRadius * unit,
                ToScreenColor( wheel.mIsTouching ? physics::kWheelTouchingColor : physics::kWheelInAirColor ) );
            draw.AddText( { corner.x + unit, top }, GetInk(), number.c_str() );

            // Without contact, or where the engine doesn't say.
            const eastl::string none{ "–" };
            const bool hasGrip{ wheel.mIsTouching && wheel.mDriveGrip > 0.0f };
            const eastl::string values[]{
                string::Format( "{:.0f} %", wheel.GetCompression() * kFullPercent ),
                string::Format( "{:.1f} kN", wheel.mLoad / kNewtonsPerKilonewton ),
                hasGrip ? string::Format( "{:.1f} kN", wheel.mDriveForce / kNewtonsPerKilonewton ) : none,
                hasGrip ? string::Format( "{:.1f} kN", wheel.mSideForce / kNewtonsPerKilonewton ) : none,
                wheel.mIsTouching ? string::Format( "{:.0f} %", wheel.mSlip * kFullPercent ) : none,
                wheel.mIsTouching ? string::Format( "{:.1f}°", glm::degrees( wheel.mSlipAngle ) ) : none,
            };

            const bool isSliding{ wheel.GetUsedGrip() >= physics::kSlidingGrip };

            for ( usize column{}; column < std::size( values ); ++column ) {
                AddTextBefore( draw, getRight( column ), top, isSliding ? imgui::GetColorU32( imgui::ThemeColor::eError ) : GetInk(), values[column] );
            }
        }
    }

    auto DrawVehicleReadout( scene::World &world, const physics::PhysicsDebugDrawSettings &settings, const scene::Camera &camera,
        const ImVec2 &minimum, const ImVec2 &end, const f32 bottom ) -> f32 {
        const auto *physics{ world.GetPhysics() };

        if ( !physics || !settings.mVehicles.mEnabled || !settings.mVehicles.mNumbers ) {
            return bottom;
        }

        const auto entity{ FindShownVehicle( *physics, world, settings.mSelectedEntity, camera.GetPosition() ) };
        const auto vehicle{ physics->ReadVehicle( entity ) };

        if ( !vehicle || vehicle->mWheels.empty() ) {
            return bottom;
        }

        auto &draw{ *ImGui::GetWindowDrawList() };
        const auto unit{ ImGui::GetFontSize() };
        const auto line{ ImGui::GetTextLineHeightWithSpacing() };
        const auto padding{ kPadding * unit };
        const auto bar{ kBarHeight * unit };
        const auto width{ kVehicleWidth * unit };

        // Name, engine, inputs and the table's titles; then as many wheels as the view has room for.
        const auto engine{ vehicle->mHasEngine ? line + bar + padding : 0.0f };
        const auto head{ padding * 3.0f + line + engine + line + bar + padding + line };
        const auto room{ glm::max( ( bottom - minimum.y - padding * 2.0f - head ) / line, 0.0f ) };
        const auto count{ glm::min( vehicle->mWheels.size(), static_cast<usize>( room ) ) };

        draw.PushClipRect( minimum, end, true );
        DrawWheelNumbers( draw, *vehicle, camera, world.GetOrigin(), minimum, end );

        if ( count == 0 ) {
            draw.PopClipRect();
            return bottom;
        }

        const auto panel{ DrawPanel( draw, minimum, bottom, width, head + line * static_cast<f32>( count ) ) };
        const auto inner{ width - padding * 2.0f };
        ImVec2 cursor{ panel.mMinimum.x + padding, panel.mMinimum.y + padding };

        draw.AddText( cursor, GetInk(), world.FindByHandle( entity )->GetComponent<scene::TagComponent>().GetTag().c_str() );
        AddTextBefore( draw, cursor.x + inner, cursor.y, GetInk(), string::Format( "{:.0f} km/h", vehicle->mSpeed * kKilometersPerHour ) );
        cursor.y += line;

        if ( vehicle->mHasEngine ) {
            draw.AddText( cursor, GetQuietInk(), string::Format( "{:.0f} / {:.0f} rpm", vehicle->mEngineSpeed, vehicle->mFastestEngineSpeed ).c_str() );
            AddTextBefore( draw, cursor.x + inner, cursor.y, GetInk(), string::Format( "{} {}", MKT_LOC( "vehicle_view_gear" ), GetGearName( vehicle->mGear ) ) );
            cursor.y += line;
            DrawBar( draw, cursor, inner, vehicle->mFastestEngineSpeed > 0.0f ? vehicle->mEngineSpeed / vehicle->mFastestEngineSpeed : 0.0f, false,
                imgui::GetColorU32( imgui::ThemeColor::eInfo ) );
            cursor.y += bar + padding;
        }

        DrawInputs( draw, *vehicle, cursor, inner );
        cursor.y += line + bar + padding * 2.0f;
        DrawWheelTable( draw, *vehicle, cursor, inner, count );
        draw.PopClipRect();
        return panel.mMinimum.y;
    }

}// namespace mikoto::editor
