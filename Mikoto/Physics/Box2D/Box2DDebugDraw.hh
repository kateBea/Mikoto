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

#ifndef MIKOTO_PHYSICS_BOX2D_DEBUG_DRAW_HH
#define MIKOTO_PHYSICS_BOX2D_DEBUG_DRAW_HH

#if defined( MIKOTO_ENABLE_BOX2D )

#include <Physics/Box2D/Box2DPhysicsWorld.hh>
#include <Physics/Features/PhysicsDebugDraw.hh>

namespace mikoto::physics {

    /** The 2D world's debug view, each body at the Z it keeps. b2World_Draw names no body in its
     * callbacks, so it can neither place bodies in Z nor draw the selected one alone; this walks
     * the world's bodies instead.
     */
    class Box2DDebugDraw final : public PhysicsDebugDraw {
    public:
        explicit Box2DDebugDraw( const Box2DPhysicsWorld &world );

        auto Draw( IPhysicsDebugRenderer &renderer, const PhysicsDebugDrawSettings &settings, const core::double3 &camera ) -> void override;

    private:
        const Box2DPhysicsWorld &mWorld;
    };

}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX2D

#endif// MIKOTO_PHYSICS_BOX2D_DEBUG_DRAW_HH
