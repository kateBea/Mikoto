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

#ifndef MIKOTO_PHYSICS_BOX3D_RAGDOLLS_HH
#define MIKOTO_PHYSICS_BOX3D_RAGDOLLS_HH

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <box3d/box3d.h>

#include <Physics/Features/PhysicsRagdollSimulation.hh>

namespace mikoto::physics {

    class Box3DPhysicsWorld;

    /** Ragdolls on Box3D: a capsule per part, held by spherical joints and hinges. */
    class Box3DRagdollSimulation final : public PhysicsRagdollSimulation {
    public:
        explicit Box3DRagdollSimulation( Box3DPhysicsWorld &world );

        auto DestroyRagdoll( PhysicsRagdollID ragdoll ) -> void override;
        auto PushRagdoll( PhysicsRagdollID ragdoll, const core::double3 &point, const core::float3 &impulse ) -> void override;
        auto PlaceRagdoll( PhysicsRagdollID ragdoll, eastl::span<const PhysicsPose> poses, eastl::span<const PhysicsPose> previous, core::f32 seconds ) -> void override;
        auto DriveRagdoll( PhysicsRagdollID ragdoll, eastl::span<const PhysicsPose> targets, eastl::span<const core::f32> shares, core::f32 step ) -> void override;

        MKT_NODISCARD auto CreateRagdoll( const PhysicsRagdollDescription &description ) -> PhysicsRagdollID override;
        MKT_NODISCARD auto ReadRagdoll( PhysicsRagdollID ragdoll, eastl::span<PhysicsPose> poses ) const -> bool override;

    private:
        // [Internal types]
        struct Part {
            b3BodyId mBody{};
            b3ShapeId mShape{};
        };

        using Ragdoll = eastl::vector<Part>;

    private:
        // [Internal usage]
        MKT_NODISCARD auto Find( PhysicsRagdollID ragdoll ) const -> const Ragdoll *;

    private:
        Box3DPhysicsWorld &mWorld;

        core::u64 mNextID{};
        ankerl::unordered_dense::map<core::u64, Ragdoll> mRagdolls{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D

#endif// MIKOTO_PHYSICS_BOX3D_RAGDOLLS_HH
