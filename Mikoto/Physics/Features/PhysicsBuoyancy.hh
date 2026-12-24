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

#ifndef MIKOTO_PHYSICS_FEATURES_PHYSICS_BUOYANCY_HH
#define MIKOTO_PHYSICS_FEATURES_PHYSICS_BUOYANCY_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsWorld.hh>

namespace mikoto::physics {

    /** The water at a body for one step. */
    struct PhysicsBuoyancyInput {
        // The water surface under the body.
        core::double3 mSurfacePoint{}; /**< absolute */
        core::float3 mSurfaceNormal{ 0.0f, 1.0f, 0.0f };

        // Forces.
        core::f32 mBuoyancy{ 1.0f }; /**< relative to water ( density / 1000 kg/m^3 times the factor ) */
        core::f32 mLinearDrag{};
        core::f32 mAngularDrag{};

        core::float3 mFlowVelocity{};

        core::f32 mStep{};
    };

    /** Buoyancy and drag from a water plane ( Jolt: Body::ApplyBuoyancyImpulse, which computes
     * the submerged volume ).
     */
    class PhysicsBuoyancy : public PhysicsFeature {
    public:
        static constexpr PhysicsCapabilityFlags kCapability{ PhysicsCapabilityFlagsBits::Buoyancy };

        virtual auto ApplyBuoyancy( PhysicsActorID actor, const PhysicsBuoyancyInput &input ) -> void = 0;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_FEATURES_PHYSICS_BUOYANCY_HH
