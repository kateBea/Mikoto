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

#ifndef MIKOTO_PHYSICS_BOX3D_UTILITY_HH
#define MIKOTO_PHYSICS_BOX3D_UTILITY_HH

#if defined( MIKOTO_ENABLE_BOX3D )

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <box3d/box3d.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsTypes.hh>

namespace mikoto::physics {

    // Box3D counts positions in doubles when it is built for large worlds ( Dependencies.cmake ).
    using Box3DPositionScalar = decltype( b3Pos{}.x );

    MKT_NODISCARD inline auto ToBox3D( const core::float3 &value ) -> b3Vec3 {
        return { value.x, value.y, value.z };
    }

    MKT_NODISCARD inline auto ToBox3D( const core::double3 &position ) -> b3Pos {
        return { static_cast<Box3DPositionScalar>( position.x ), static_cast<Box3DPositionScalar>( position.y ), static_cast<Box3DPositionScalar>( position.z ) };
    }

    MKT_NODISCARD inline auto ToBox3D( const core::quat &rotation ) -> b3Quat {
        return { .v = { rotation.x, rotation.y, rotation.z }, .s = rotation.w };
    }

    MKT_NODISCARD inline auto ToFloat3( const b3Vec3 value ) -> core::float3 {
        return { value.x, value.y, value.z };
    }

    MKT_NODISCARD inline auto ToDouble3( const b3Pos position ) -> core::double3 {
        return { position.x, position.y, position.z };
    }

    MKT_NODISCARD inline auto ToQuat( const b3Quat rotation ) -> core::quat {
        return { rotation.s, rotation.v.x, rotation.v.y, rotation.v.z };
    }

    MKT_NODISCARD inline auto ToPose( const b3WorldTransform &transform ) -> PhysicsPose {
        return { .mPosition = ToDouble3( transform.p ), .mRotation = ToQuat( transform.q ) };
    }

    MKT_NODISCARD inline auto GetActorOf( const b3BodyId body ) -> PhysicsActorID {
        return PhysicsActorID{ b3StoreBodyId( body ) };
    }

    MKT_NODISCARD inline auto GetBodyOf( const PhysicsActorID actor ) -> b3BodyId {
        return actor.IsValid() ? b3LoadBodyId( actor.mValue ) : b3_nullBodyId;
    }

    /** Box3D computes mass from density and volume; the scene gives a mass. Both mass and inertia are
     * linear in density, so they are scaled. */
    auto SetBox3DMass( b3BodyId body, core::f32 mass, const core::float3 &centerOffset = {} ) -> void;
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D

#endif// MIKOTO_PHYSICS_BOX3D_UTILITY_HH
