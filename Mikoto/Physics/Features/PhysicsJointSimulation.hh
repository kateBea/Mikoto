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

#ifndef MIKOTO_PHYSICS_FEATURES_PHYSICS_JOINT_SIMULATION_HH
#define MIKOTO_PHYSICS_FEATURES_PHYSICS_JOINT_SIMULATION_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/variant.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsWorld.hh>

#include <Scene/Components/PhysicsComponents.hh>

namespace mikoto::physics {

    /** A joint's authored settings: the joint components are plain data, so they serve as the
     * description directly. Body references and anchors are resolved by the caller.
     */
    using PhysicsJointSettings = eastl::variant<
        const scene::DistanceJointComponent *,
        const scene::FixedJointComponent *,
        const scene::PointJointComponent *,
        const scene::HingeJointComponent *,
        const scene::SliderJointComponent *,
        const scene::ConeJointComponent *,
        const scene::SwingTwistJointComponent *,
        const scene::SixDofJointComponent *,
        const scene::PathJointComponent *,
        const scene::GearJointComponent *,
        const scene::RackAndPinionJointComponent *,
        const scene::PulleyJointComponent *>;

    /** A joint and the two bodies it holds. */
    struct PhysicsJointDescription {
        PhysicsJointSettings mSettings{};
        PhysicsActorID mActorA{};
        PhysicsActorID mActorB{}; /**< invalid: fixed to the world, where anchor B is an absolute world point */

        /** Gears couple two hinges; rack and pinion a hinge and a slider. */
        PhysicsJointID mDependencyA{};
        PhysicsJointID mDependencyB{};
    };

    /** One plank of a chain ( bridges ): neighbours are linked at their facing box corners. */
    struct PhysicsChainLink {
        PhysicsActorID mActor{};
        core::float3 mHalfExtents{}; /**< scaled box half extents */
    };

    /** Joints between actors ( Jolt: TwoBodyConstraint ). */
    class PhysicsJointSimulation : public PhysicsFeature {
    public:
        static constexpr PhysicsCapabilityFlags kCapability{ PhysicsCapabilityFlagsBits::Joints };

        /** Removes a joint and wakes the dynamic actors it held. */
        virtual auto DestroyJoint( PhysicsJointID joint ) -> void = 0;

        /** Removes a chain's links and restores its segments' collision. */
        virtual auto DestroyChain( PhysicsChainID chain ) -> void = 0;

        /** The joint, or an invalid handle with @p error set from invalid settings. */
        MKT_NODISCARD virtual auto CreateJoint( const PhysicsJointDescription &description, eastl::string &error ) -> PhysicsJointID = 0;

        /** Gives a running joint its settings' new limits, springs and motor; the anchors and
         * bodies stay as created.
         * @return False when the joint or the settings cannot change in place: recreate it.
         */
        MKT_NODISCARD virtual auto UpdateJoint( PhysicsJointID joint, const PhysicsJointSettings &settings ) -> bool = 0;

        /** Where a joint is on its free axis: a hinge's angle in radians, a slider's offset or a
         * distance joint's length in metres.
         * @return False for joints without such an axis.
         */
        MKT_NODISCARD virtual auto ReadJoint( PhysicsJointID joint, core::f32 &position ) const -> bool = 0;

        /** The force in newtons the joint needed to hold in the last step, which took
         * @p step seconds; 0 for a joint that is gone.
         */
        MKT_NODISCARD virtual auto ReadJointForce( PhysicsJointID joint, core::f32 step ) const -> core::f32 = 0;

        /** Links consecutive segments, which then stop colliding with their neighbours. */
        MKT_NODISCARD virtual auto CreateChain( eastl::span<const PhysicsChainLink> links, core::u64 group ) -> PhysicsChainID = 0;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_FEATURES_PHYSICS_JOINT_SIMULATION_HH
