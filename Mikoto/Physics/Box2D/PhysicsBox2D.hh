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

#ifndef MIKOTO_PHYSICS_PHYSICS_BOX2D_HH
#define MIKOTO_PHYSICS_PHYSICS_BOX2D_HH

#if defined( MIKOTO_ENABLE_BOX2D )

#include <Physics/PhysicsEngine.hh>

namespace mikoto::physics {

    /** Owns Box2D's allocator registration; scene worlds must shut down first. */
    class PhysicsBox2D final : public IPhysicsEngine {
    public:
        ~PhysicsBox2D() override;

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        MKT_NODISCARD auto GetBackend() const -> PhysicsBackend override;
        MKT_NODISCARD auto GetName() const -> eastl::string_view override;

        // No worlds yet ( phase 45 ): no capabilities, no shapes, no worlds.
        MKT_NODISCARD auto GetCapabilities() const -> PhysicsCapabilityFlags override;
        MKT_NODISCARD auto CookShape( const ColliderShapeDescription &description, eastl::string &error ) const -> ShapeHandle override;
        MKT_NODISCARD auto CreateWorld( const PhysicsWorldDescription &description ) -> eastl::unique_ptr<IPhysicsWorld> override;
    };
}

#endif// MIKOTO_ENABLE_BOX2D

#endif// MIKOTO_PHYSICS_PHYSICS_BOX2D_HH
