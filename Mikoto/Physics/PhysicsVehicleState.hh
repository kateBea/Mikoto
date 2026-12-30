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

#ifndef MIKOTO_PHYSICS_PHYSICS_VEHICLE_STATE_HH
#define MIKOTO_PHYSICS_PHYSICS_VEHICLE_STATE_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::physics {

    /**
     * A wheel as the last step left it. Positions are absolute, directions are the world's, lengths are in
     * meters, forces in newtons and angles in radians.
     */
    struct PhysicsWheelState {
        // The wheel.
        core::double3 mCenter{};
        core::float3 mForward{ 0.0f, 0.0f, 1.0f }; /**< where it rolls to, steering included */
        core::float3 mUp{ 0.0f, 1.0f, 0.0f };
        core::float3 mAxle{ 1.0f, 0.0f, 0.0f };
        core::float3 mSpoke{ 0.0f, 1.0f, 0.0f };   /**< turns with the wheel */
        core::f32 mRadius{};
        core::f32 mWidth{};
        core::f32 mSteerAngle{}; /**< positive to the left */

        // Its suspension, from where it is fixed to the chassis.
        core::double3 mAttachment{};
        core::float3 mSuspensionDirection{ 0.0f, -1.0f, 0.0f };
        core::f32 mSuspensionLength{};
        core::f32 mShortestSuspension{};
        core::f32 mLongestSuspension{};

        // The ground below it.
        bool mIsTouching{};
        core::double3 mContact{};
        core::float3 mContactNormal{ 0.0f, 1.0f, 0.0f };
        core::float3 mContactForward{ 0.0f, 0.0f, 1.0f };
        core::float3 mContactSide{ 1.0f, 0.0f, 0.0f };

        core::f32 mLoad{};      /**< what the suspension carries, along the normal */
        core::f32 mDriveForce{}; /**< along the contact's forward direction; negative brakes */
        core::f32 mSideForce{};
        core::f32 mDriveGrip{}; /**< the most the tire can pass on before it slides; zero where the engine doesn't say */
        core::f32 mSideGrip{};

        core::f32 mSlip{};      /**< -1 locked, 0 rolling, 1 spinning on the spot */
        core::f32 mSlipAngle{}; /**< between where the wheel points and where it goes */

        /** How far the suspension is pressed in, from 0 to 1. */
        MKT_NODISCARD auto GetCompression() const -> core::f32;

        /** The share of the tire's grip that is used, from 0 to 1. */
        MKT_NODISCARD auto GetUsedGrip() const -> core::f32;
    };

    /** A vehicle as the last step left it, in the units of PhysicsWheelState. */
    struct PhysicsVehicleState {
        core::double3 mCenterOfMass{};
        core::float3 mVelocity{};
        core::f32 mSpeed{};  /**< forward, in meters per second; negative backward */
        core::f32 mWeight{};
        bool mIsAsleep{};

        // The engine; none on six-DOF vehicles, whose motors turn the wheels.
        bool mHasEngine{};
        core::f32 mEngineSpeed{};        /**< revolutions per minute */
        core::f32 mFastestEngineSpeed{};
        core::i32 mGear{};               /**< -1 reverse, 0 neutral */

        // What the driver asks for: steering and throttle from -1 to 1, brakes from 0 to 1.
        core::f32 mThrottle{};
        core::f32 mSteer{};
        core::f32 mBrake{};
        core::f32 mHandBrake{};

        eastl::vector<PhysicsWheelState> mWheels{};
    };

}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_VEHICLE_STATE_HH
