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


#ifndef MIKOTO_PHYSICS_FEATURES_PHYSICS_DESTRUCTION_HH
#define MIKOTO_PHYSICS_FEATURES_PHYSICS_DESTRUCTION_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsWorld.hh>

namespace mikoto::physics {

    /** Something touched a watched actor during a step. Speeds are those before the solver changed them. */
    struct PhysicsImpact {
        PhysicsActorID mActor{}; /**< the watched one */
        PhysicsActorID mOther{};

        core::double3 mPoint{}; /**< absolute */
        core::float3 mNormal{}; /**< from the other one toward the watched one */
        core::f32 mSpeed{};     /**< metres per second at which they come together */
        core::f32 mImpulse{};   /**< newton seconds that kept them apart; 0 where the engine doesn't tell */

        // The other one.
        core::float3 mLinearVelocity{};
        core::float3 mAngularVelocity{};
        core::f32 mOtherInverseMass{}; /**< 0 for what nothing moves */

        core::f32 mInverseMass{}; /**< of the watched one */
    };

    /** What the bridge needs to break things: what hits them, what they stand on, and waking what lay on them. */
    class PhysicsDestruction : public PhysicsFeature {
    public:
        static constexpr PhysicsCapabilityFlags kCapability{ PhysicsCapabilityFlagsBits::Destruction };

        /** Reports what touches an actor from the next step on. */
        virtual auto Watch( PhysicsActorID actor ) -> void = 0;

        /** Call it before the actor is destroyed. */
        virtual auto Unwatch( PhysicsActorID actor ) -> void = 0;

        /** Wakes the bodies in a box: what they lay on may be gone. */
        virtual auto Wake( const PhysicsBounds &bounds ) -> void = 0;

        /** What touched watched actors since the last call, once per step and pair of surfaces. */
        MKT_NODISCARD virtual auto TakeImpacts() -> eastl::vector<PhysicsImpact> = 0;

        /** The user data of the static bodies closer to a shape than @p distance, each once. */
        MKT_NODISCARD virtual auto FindStatic( const ShapeHandle &shape, const PhysicsPose &pose, core::f32 distance ) const -> eastl::vector<core::u64> = 0;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_FEATURES_PHYSICS_DESTRUCTION_HH
