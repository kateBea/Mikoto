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

#ifndef MIKOTO_PHYSICS_BOX3D_JOINTS_HH
#define MIKOTO_PHYSICS_BOX3D_JOINTS_HH

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <box3d/box3d.h>

#include <Physics/Features/PhysicsJointSimulation.hh>

namespace mikoto::physics {

    /** How far a limb may turn, in radians. */
    struct Box3DSwingLimits {
        core::f32 mSwing{}; /**< to each side, about the frames' Y axis */
        core::f32 mSide{};  /**< to each side, about their Z axis */
        core::f32 mMinTwist{};
        core::f32 mMaxTwist{};
        core::f32 mFriction{}; /**< newton metres that resist turning */
    };

    /** Joins two bodies as an arm joins a shoulder: the frames' X axes stay within a cone, and turn about
     * themselves within the twist limits. Box3D's cone is round, so a joint that hardly moves sideways,
     * such as a knee, becomes a hinge. */
    MKT_NODISCARD auto CreateBox3DSwingJoint( b3WorldId world, const b3JointDef &base, const Box3DSwingLimits &limits ) -> b3JointId;

    /** The scene's joints on Box3D: distance, weld, spherical, revolute and prismatic joints. */
    class Box3DJointSimulation final : public PhysicsJointSimulation {
    public:
        explicit Box3DJointSimulation( b3WorldId world );

        auto DestroyJoint( PhysicsJointID joint ) -> void override;
        auto DestroyChain( PhysicsChainID chain ) -> void override;

        MKT_NODISCARD auto ReadJoint( PhysicsJointID joint, core::f32 &position ) const -> bool override;
        MKT_NODISCARD auto ReadJointForce( PhysicsJointID joint, core::f32 step ) const -> core::f32 override;
        MKT_NODISCARD auto UpdateJoint( PhysicsJointID joint, const PhysicsJointSettings &settings ) -> bool override;
        MKT_NODISCARD auto CreateChain( eastl::span<const PhysicsChainLink> links, core::u64 group ) -> PhysicsChainID override;
        MKT_NODISCARD auto CreateJoint( const PhysicsJointDescription &description, eastl::string &error ) -> PhysicsJointID override;

    private:
        b3WorldId mWorld{};

        // A static body without shapes, for joints fixed to the world.
        b3BodyId mGround{};

        core::u64 mNextChain{};
        ankerl::unordered_dense::map<core::u64, eastl::vector<b3JointId>> mChains{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D

#endif// MIKOTO_PHYSICS_BOX3D_JOINTS_HH
