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

#ifndef MIKOTO_PHYSICS_VEHICLE_DEBUG_DRAW_HH
#define MIKOTO_PHYSICS_VEHICLE_DEBUG_DRAW_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsDebugRenderer.hh>
#include <Physics/PhysicsVehicleState.hh>

namespace mikoto::physics {

    // The colors of what is drawn, also for its numbers. Linear.
    inline constexpr core::float4 kWheelTouchingColor{ 0.12f, 0.85f, 0.25f, 1.0f };
    inline constexpr core::float4 kWheelInAirColor{ 1.0f, 0.10f, 0.08f, 1.0f };
    inline constexpr core::float4 kWheelLoadColor{ 0.10f, 0.45f, 1.0f, 1.0f };
    inline constexpr core::float4 kWheelDriveColor{ 1.0f, 0.35f, 0.02f, 1.0f };
    inline constexpr core::float4 kWheelSideColor{ 0.85f, 0.10f, 0.90f, 1.0f };

    /** The share of a tire's grip from which it counts as sliding. */
    inline constexpr core::f32 kSlidingGrip{ 0.98f };

    /**
     * Draws a vehicle's wheels, suspension, contacts and forces, as the settings ask. Forces are arrows: the
     * weight that rests on one wheel is half a meter long.
     */
    auto DrawVehicle( IPhysicsDebugRenderer &renderer, const PhysicsVehicleState &vehicle, const VehicleDebugDrawSettings &settings ) -> void;

}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_VEHICLE_DEBUG_DRAW_HH
