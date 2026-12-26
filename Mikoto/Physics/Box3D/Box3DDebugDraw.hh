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

#ifndef MIKOTO_PHYSICS_BOX3D_DEBUG_DRAW_HH
#define MIKOTO_PHYSICS_BOX3D_DEBUG_DRAW_HH

#if defined( MIKOTO_ENABLE_BOX3D )

#include <box3d/box3d.h>

#include <Physics/Features/PhysicsDebugDraw.hh>

namespace mikoto::physics {

    class Box3DPhysicsWorld;

    /** Draws Box3D's shapes, bodies and joints as lines, for the debug view and for replays. */
    class Box3DPen {
    public:
        explicit Box3DPen( IPhysicsDebugRenderer &renderer, const core::double3 &camera );

        auto Line( const core::double3 &from, const core::double3 &to, const core::float4 &color ) const -> void;
        auto Cross( const core::double3 &center, core::f32 size, const core::float4 &color ) const -> void;
        auto Frame( const PhysicsPose &frame, core::f32 length ) const -> void;
        auto Box( const b3AABB &bounds, const core::float4 &color ) const -> void;

        /** An arc from one angle to another, in radians: @p x is where it starts, @p y a quarter further. */
        auto Arc( const core::double3 &center, const core::float3 &x, const core::float3 &y, core::f32 from, core::f32 to, const core::float4 &color ) const -> void;
        auto Sphere( const core::double3 &center, core::f32 radius, const core::float4 &color ) const -> void;
        auto Capsule( const core::double3 &from, const core::double3 &to, core::f32 radius, const core::float4 &color ) const -> void;

        /** Every shape of a body: green while it moves or can't, red while it sleeps. Of meshes and height
         * fields only what is near the camera. */
        auto Shapes( b3BodyId body ) const -> void;

        /** Where a body touches others. Pairs are drawn once unless @p isAlone. */
        auto Contacts( b3BodyId body, bool isAlone ) const -> void;

        auto Joint( b3JointId joint, const PhysicsDebugDrawSettings &settings ) const -> void;

        /** Box3D's own drawing, ending up here. It keeps a pointer to the pen. */
        MKT_NODISCARD auto MakeCallbacks() const -> b3DebugDraw;

    private:
        // [Internal usage]
        auto Shape( b3ShapeId shape, const PhysicsPose &pose, const core::float4 &color ) const -> void;
        auto Mesh( const b3Mesh &mesh, const PhysicsPose &pose, const core::float4 &color ) const -> void;
        auto HeightField( const b3HeightFieldData &field, const PhysicsPose &pose, const core::float4 &color ) const -> void;

    private:
        IPhysicsDebugRenderer &mRenderer;
        core::double3 mCamera{};
    };

    /** The debug view of a Box3D world. */
    class Box3DDebugDraw final : public PhysicsDebugDraw {
    public:
        explicit Box3DDebugDraw( const Box3DPhysicsWorld &world );

        auto Draw( IPhysicsDebugRenderer &renderer, const PhysicsDebugDrawSettings &settings, const core::double3 &camera ) -> void override;

    private:
        const Box3DPhysicsWorld &mWorld;
    };
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D

#endif// MIKOTO_PHYSICS_BOX3D_DEBUG_DRAW_HH
