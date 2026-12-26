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

#ifndef MIKOTO_PHYSICS_BOX3D_DESTRUCTION_HH
#define MIKOTO_PHYSICS_BOX3D_DESTRUCTION_HH

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <box3d/box3d.h>

#include <Physics/Features/PhysicsDestruction.hh>

namespace mikoto::physics {

    class Box3DPhysicsWorld;

    /** Tells what touches things that can break, read from Box3D's contacts after each step. Box3D knows
     * the impulse that held them apart, so what is stacked on them counts with its whole weight. */
    class Box3DDestruction final : public PhysicsDestruction {
    public:
        explicit Box3DDestruction( Box3DPhysicsWorld &world );

        auto Watch( PhysicsActorID actor ) -> void override;
        auto Unwatch( PhysicsActorID actor ) -> void override;
        auto Wake( const PhysicsBounds &bounds ) -> void override;

        /** Remembers how fast everything is before the solver changes it. */
        auto StartStep() -> void;
        auto FinishStep() -> void;

        MKT_NODISCARD auto TakeImpacts() -> eastl::vector<PhysicsImpact> override;
        MKT_NODISCARD auto FindStatic( const ShapeHandle &shape, const PhysicsPose &pose, core::f32 distance ) const -> eastl::vector<core::u64> override;

    private:
        // [Internal types]
        struct Speed {
            core::float3 mLinear{};
            core::float3 mAngular{};
        };

    private:
        // [Internal usage]
        auto ReadContact( b3BodyId watched, const b3ContactData &contact ) -> void;

    private:
        Box3DPhysicsWorld &mWorld;

        ankerl::unordered_dense::set<core::u64> mWatched{};
        ankerl::unordered_dense::map<core::u64, Speed> mSpeeds{};
        eastl::vector<PhysicsImpact> mImpacts{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D

#endif// MIKOTO_PHYSICS_BOX3D_DESTRUCTION_HH
