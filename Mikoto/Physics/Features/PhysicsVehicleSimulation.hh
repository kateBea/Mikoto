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

#ifndef MIKOTO_PHYSICS_FEATURES_PHYSICS_VEHICLE_SIMULATION_HH
#define MIKOTO_PHYSICS_FEATURES_PHYSICS_VEHICLE_SIMULATION_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsVehicleState.hh>
#include <Physics/PhysicsWorld.hh>

#include <Scene/Components/PhysicsComponents.hh>

namespace mikoto::physics {

    /** Wheeled, motorcycle, tracked and six-DOF vehicles on a dynamic chassis actor
     * ( Jolt: VehicleConstraint, or cylinder wheel bodies on six-DOF constraints ).
     */
    class PhysicsVehicleSimulation : public PhysicsFeature {
    public:
        static constexpr PhysicsCapabilityFlags kCapability{ PhysicsCapabilityFlagsBits::Vehicles };

        /** Detaches the vehicle from its chassis; before the chassis is recooked or destroyed. */
        virtual auto DestroyVehicle( PhysicsVehicleID vehicle ) -> void = 0;

        /** Throttle, steering and brakes from @p settings; any input wakes the chassis. */
        virtual auto SetVehicleInput( PhysicsVehicleID vehicle, const scene::VehicleComponent &settings ) -> void = 0;

        MKT_NODISCARD virtual auto CreateVehicle( PhysicsActorID chassis, const scene::VehicleComponent &settings, eastl::string &error ) -> PhysicsVehicleID = 0;

        /** A wheel's transform relative to the chassis actor ( its origin, not its centre of mass )
         * at the same step, axle along local X; without spin when @p followSpin is false. Relative,
         * so a wheel shown under its chassis shares the chassis's interpolation between steps.
         * @return False for a wheel the vehicle does not have.
         */
        MKT_NODISCARD virtual auto ReadWheelLocalTransform( PhysicsVehicleID vehicle, core::u32 wheel, bool followSpin, core::float4x4 &transform ) const -> bool = 0;

        /** What the last step made of a vehicle, for debug views; its inputs stay as they are in @p state.
         * @return False for a vehicle the world does not have.
         */
        MKT_NODISCARD virtual auto ReadVehicleState( PhysicsVehicleID vehicle, PhysicsVehicleState &state ) const -> bool = 0;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_FEATURES_PHYSICS_VEHICLE_SIMULATION_HH
