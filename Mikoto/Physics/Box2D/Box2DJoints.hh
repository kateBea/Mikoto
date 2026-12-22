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

#ifndef MIKOTO_PHYSICS_BOX2D_JOINTS_HH
#define MIKOTO_PHYSICS_BOX2D_JOINTS_HH

#if defined( MIKOTO_ENABLE_BOX2D )

#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <box2d/box2d.h>

#include <Physics/Features/PhysicsJointSimulation.hh>

namespace mikoto::physics {

    /** The scene's joints on Box2D: distance, weld, revolute and prismatic joints.
     * A joint's frame keeps its anchor's X and Y and its turn about Z; hinges and points always
     * turn about Z, whatever axis the 3D frame names.
     * https://box2d.org/documentation/md_simulation.html
     */
    class Box2DJointSimulation final : public PhysicsJointSimulation {
    public:
        explicit Box2DJointSimulation( b2WorldId world );

        auto DestroyJoint( PhysicsJointID joint ) -> void override;
        auto DestroyChain( PhysicsChainID chain ) -> void override;

        MKT_NODISCARD auto ReadJoint( PhysicsJointID joint, core::f32 &position ) const -> bool override;
        MKT_NODISCARD auto ReadJointForce( PhysicsJointID joint, core::f32 step ) const -> core::f32 override;
        MKT_NODISCARD auto UpdateJoint( PhysicsJointID joint, const PhysicsJointSettings &settings ) -> bool override;
        MKT_NODISCARD auto CreateChain( eastl::span<const PhysicsChainLink> links, core::u64 group ) -> PhysicsChainID override;
        MKT_NODISCARD auto CreateJoint( const PhysicsJointDescription &description, eastl::string &error ) -> PhysicsJointID override;

    private:
        b2WorldId mWorld{};
        // A static body without shapes, for joints fixed to the world.
        b2BodyId mGround{};
        core::u64 mNextChain{};
        ankerl::unordered_dense::map<core::u64, eastl::vector<b2JointId>> mChains{};
    };

}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX2D

#endif// MIKOTO_PHYSICS_BOX2D_JOINTS_HH
