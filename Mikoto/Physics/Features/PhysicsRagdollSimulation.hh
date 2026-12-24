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

#ifndef MIKOTO_PHYSICS_FEATURES_PHYSICS_RAGDOLL_SIMULATION_HH
#define MIKOTO_PHYSICS_FEATURES_PHYSICS_RAGDOLL_SIMULATION_HH

#include <EASTL/span.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsWorld.hh>

namespace mikoto::physics {

    /** A capsule of a ragdoll, hung from another. Everything is given in the pose the character rests in;
     * the part's own frame is its joint's. */
    struct PhysicsRagdollPart {
        /** The part it hangs from, which comes before it; -1 for the first. */
        core::i32 mParent{ -1 };
        PhysicsPose mRest{};

        // The capsule's ends, in the part's own frame.
        core::float3 mStart{};
        core::float3 mEnd{};
        core::f32 mRadius{};
        core::f32 mMass{ 1.0f };

        /** World directions: along the part, the middle of its range, and the hinge it bends about. */
        core::float3 mAlong{ 0.0f, -1.0f, 0.0f };
        core::float3 mMiddle{ 0.0f, -1.0f, 0.0f };
        core::float3 mHinge{ 1.0f, 0.0f, 0.0f };

        /** Radians to each side: about the hinge, sideways, and about its length. */
        core::f32 mSwing{};
        core::f32 mSide{};
        core::f32 mTwist{};
    };

    /** The bodies of a ragdoll and how they hang together. */
    struct PhysicsRagdollDescription {
        eastl::span<const PhysicsRagdollPart> mParts{};
        /** The actor contacts and queries report. */
        core::u64 mUserData{};
        core::u32 mLayer{};
    };

    /** Bodies of characters that fall, or that give way while they follow an animation. They meet the
     * world and each other, but not character controllers. */
    class PhysicsRagdollSimulation : public PhysicsFeature {
    public:
        static constexpr PhysicsCapabilityFlags kCapability{ PhysicsCapabilityFlagsBits::Ragdolls };

        virtual auto DestroyRagdoll( PhysicsRagdollID ragdoll ) -> void = 0;

        /** Puts the parts somewhere, moving as they did there. */
        virtual auto PlaceRagdoll( PhysicsRagdollID ragdoll, eastl::span<const PhysicsPose> poses, eastl::span<const PhysicsPose> previous, core::f32 seconds ) -> void = 0;

        /** Pulls each part toward a pose for the coming step. With a share of 1 it is there after the
         * step, with less it gives way to what pushes it, and with 0 it falls. */
        virtual auto DriveRagdoll( PhysicsRagdollID ragdoll, eastl::span<const PhysicsPose> targets, eastl::span<const core::f32> shares, core::f32 step ) -> void = 0;

        /** Pushes the part nearest to @p point there, in newton seconds. */
        virtual auto PushRagdoll( PhysicsRagdollID ragdoll, const core::double3 &point, const core::float3 &impulse ) -> void = 0;

        /** One part per @p PhysicsRagdollPart; an invalid ID when the world has no room for them. */
        MKT_NODISCARD virtual auto CreateRagdoll( const PhysicsRagdollDescription &description ) -> PhysicsRagdollID = 0;

        /** Whether it still moves. */
        MKT_NODISCARD virtual auto ReadRagdoll( PhysicsRagdollID ragdoll, eastl::span<PhysicsPose> poses ) const -> bool = 0;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_FEATURES_PHYSICS_RAGDOLL_SIMULATION_HH
