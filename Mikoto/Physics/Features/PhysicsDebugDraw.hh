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

#ifndef MIKOTO_PHYSICS_FEATURES_PHYSICS_DEBUG_DRAW_HH
#define MIKOTO_PHYSICS_FEATURES_PHYSICS_DEBUG_DRAW_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsDebugRenderer.hh>
#include <Physics/PhysicsWorld.hh>

namespace mikoto::physics {

    /** The world's debug view: shapes, bounds, axes, velocities and joints. */
    class PhysicsDebugDraw : public PhysicsFeature {
    public:
        static constexpr PhysicsCapabilityFlags kCapability{ PhysicsCapabilityFlagsBits::DebugDraw };

        /** @param camera Absolute camera position, for level of detail. */
        virtual auto Draw( IPhysicsDebugRenderer &renderer, const PhysicsDebugDrawSettings &settings, const core::double3 &camera ) -> void = 0;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_FEATURES_PHYSICS_DEBUG_DRAW_HH
