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

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Core/Profiler.hh>

#include <Physics/VehicleDebugDraw.hh>

namespace mikoto::physics {
    using namespace mikoto::core;

    static constexpr u32 kCircleSegments{ 24 };
    static constexpr u32 kRimLines{ 6 };

    // In meters.
    static constexpr f32 kWeightLength{ 0.5f };
    static constexpr f32 kNormalLength{ 0.3f };
    static constexpr f32 kLimitTick{ 0.08f };
    static constexpr f32 kCrossSize{ 0.06f };
    static constexpr f32 kCenterSize{ 0.15f };
    static constexpr f32 kShortestArrow{ 0.01f };

    // Of an arrow's length.
    static constexpr f32 kHeadLength{ 0.2f };
    static constexpr f32 kHeadWidth{ 0.08f };

    // The velocity arrow ends where the vehicle will be after this many seconds.
    static constexpr f32 kVelocitySeconds{ 0.25f };

    static constexpr float4 kTireColor{ 0.75f, 0.75f, 0.78f, 1.0f };
    static constexpr float4 kLimitColor{ 0.95f, 0.75f, 0.10f, 1.0f };
    static constexpr float4 kNormalColor{ 0.10f, 0.85f, 0.90f, 1.0f };
    static constexpr float4 kGripColor{ 0.45f, 0.45f, 0.48f, 1.0f };
    static constexpr float4 kSlidingColor{ 1.0f, 0.02f, 0.02f, 1.0f };
    static constexpr float4 kMotionColor{ 1.0f, 1.0f, 1.0f, 1.0f };

    static auto DrawArrow( IPhysicsDebugRenderer &renderer, const double3 &from, const float3 &vector, const float3 &side, const float4 &color ) -> void {
        const auto length{ glm::length( vector ) };

        if ( length < kShortestArrow ) {
            return;
        }

        const auto end{ from + double3{ vector } };
        const auto neck{ end - double3{ vector * kHeadLength } };
        const auto width{ double3{ side * length * kHeadWidth } };
        renderer.DrawLine( from, end, color );
        renderer.DrawLine( end, neck + width, color );
        renderer.DrawLine( end, neck - width, color );
    }

    static auto DrawCross( IPhysicsDebugRenderer &renderer, const double3 &center, const f32 size, const float4 &color ) -> void {
        for ( i32 axis{}; axis < 3; ++axis ) {
            double3 arm{};
            arm[axis] = size;
            renderer.DrawLine( center - arm, center + arm, color );
        }
    }

    static auto DrawEllipse( IPhysicsDebugRenderer &renderer, const double3 &center, const float3 &a, const float3 &b, const float4 &color ) -> void {
        auto previous{ center + double3{ a } };

        for ( u32 segment{ 1 }; segment <= kCircleSegments; ++segment ) {
            const auto angle{ glm::two_pi<f32>() * static_cast<f32>( segment ) / static_cast<f32>( kCircleSegments ) };
            const auto next{ center + double3{ a * glm::cos( angle ) + b * glm::sin( angle ) } };
            renderer.DrawLine( previous, next, color );
            previous = next;
        }
    }

    static auto DrawTire( IPhysicsDebugRenderer &renderer, const PhysicsWheelState &wheel ) -> void {
        const auto half{ double3{ wheel.mAxle * wheel.mWidth * 0.5f } };
        const auto forward{ wheel.mForward * wheel.mRadius };
        const auto up{ wheel.mUp * wheel.mRadius };

        DrawEllipse( renderer, wheel.mCenter - half, forward, up, kTireColor );
        DrawEllipse( renderer, wheel.mCenter + half, forward, up, kTireColor );

        for ( u32 line{}; line < kRimLines; ++line ) {
            const auto angle{ glm::two_pi<f32>() * static_cast<f32>( line ) / static_cast<f32>( kRimLines ) };
            const auto rim{ double3{ forward * glm::cos( angle ) + up * glm::sin( angle ) } };
            renderer.DrawLine( wheel.mCenter + rim - half, wheel.mCenter + rim + half, kTireColor );
        }

        // Both show whether it turns, and which way.
        const auto spoke{ double3{ wheel.mSpoke * wheel.mRadius } };
        renderer.DrawLine( wheel.mCenter - half, wheel.mCenter - half + spoke, kTireColor );
        renderer.DrawLine( wheel.mCenter + half, wheel.mCenter + half + spoke, kTireColor );
    }

    static auto DrawSuspension( IPhysicsDebugRenderer &renderer, const PhysicsWheelState &wheel ) -> void {
        renderer.DrawLine( wheel.mAttachment, wheel.mCenter, wheel.mIsTouching ? kWheelTouchingColor : kWheelInAirColor );

        // Ticks at the shortest and the longest it gets.
        for ( const auto limit: { wheel.mShortestSuspension, wheel.mLongestSuspension } ) {
            const auto center{ wheel.mAttachment + double3{ wheel.mSuspensionDirection * limit } };
            const auto along{ double3{ wheel.mForward * kLimitTick } };
            const auto across{ double3{ wheel.mAxle * kLimitTick } };
            renderer.DrawLine( center - along, center + along, kLimitColor );
            renderer.DrawLine( center - across, center + across, kLimitColor );
        }
    }

    static auto DrawForces( IPhysicsDebugRenderer &renderer, const PhysicsWheelState &wheel, const f32 metersPerNewton ) -> void {
        DrawArrow( renderer, wheel.mContact, wheel.mContactNormal * wheel.mLoad * metersPerNewton, wheel.mContactForward, kWheelLoadColor );

        if ( wheel.mDriveGrip <= 0.0f || wheel.mSideGrip <= 0.0f ) {
            return;
        }

        // A tire slides once an arrow reaches the ring, which is then red.
        const bool isSliding{ wheel.GetUsedGrip() >= kSlidingGrip };
        const auto drive{ wheel.mContactForward * metersPerNewton };
        const auto side{ wheel.mContactSide * metersPerNewton };
        DrawEllipse( renderer, wheel.mContact, drive * wheel.mDriveGrip, side * wheel.mSideGrip, isSliding ? kSlidingColor : kGripColor );
        DrawArrow( renderer, wheel.mContact, drive * wheel.mDriveForce, wheel.mContactSide, kWheelDriveColor );
        DrawArrow( renderer, wheel.mContact, side * wheel.mSideForce, wheel.mContactForward, kWheelSideColor );
    }

    auto DrawVehicle( IPhysicsDebugRenderer &renderer, const PhysicsVehicleState &vehicle, const VehicleDebugDrawSettings &settings ) -> void {
        MKT_BEGIN_PROFILER();

        const auto weightOnWheel{ vehicle.mWeight / static_cast<f32>( glm::max( vehicle.mWheels.size(), usize{ 1 } ) ) };
        const auto metersPerNewton{ weightOnWheel > 0.0f ? kWeightLength / weightOnWheel : 0.0f };

        for ( const auto &wheel: vehicle.mWheels ) {
            if ( settings.mWheels ) {
                DrawTire( renderer, wheel );
            }

            if ( settings.mSuspension ) {
                DrawSuspension( renderer, wheel );
            }

            if ( !wheel.mIsTouching ) {
                continue;
            }

            if ( settings.mContacts ) {
                DrawCross( renderer, wheel.mContact, kCrossSize, kNormalColor );

                // The load points the same way.
                if ( !settings.mForces ) {
                    DrawArrow( renderer, wheel.mContact, wheel.mContactNormal * kNormalLength, wheel.mContactSide, kNormalColor );
                }
            }

            if ( settings.mForces ) {
                DrawForces( renderer, wheel, metersPerNewton );
            }
        }

        if ( settings.mMotion ) {
            DrawCross( renderer, vehicle.mCenterOfMass, kCenterSize, kMotionColor );

            const auto side{ glm::cross( vehicle.mVelocity, float3{ 0.0f, 1.0f, 0.0f } ) };
            const auto length{ glm::length( side ) };
            DrawArrow( renderer, vehicle.mCenterOfMass, vehicle.mVelocity * kVelocitySeconds, length > 0.0f ? side / length : float3{ 1.0f, 0.0f, 0.0f }, kMotionColor );
        }
    }

}// namespace mikoto::physics
