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

#ifndef MIKOTO_PHYSICS_PHYSICS_ENGINE_HH
#define MIKOTO_PHYSICS_PHYSICS_ENGINE_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Service.hh>

#include <Physics/PhysicsCapabilities.hh>
#include <Physics/PhysicsWorldDescription.hh>
#include <Physics/Shape.hh>

namespace mikoto::physics {

    class IPhysicsWorld;

    /** One physics backend, process-wide: its SDK state, job system and shape cooking. The
     * physics service creates it on first request; every world it created shuts down first.
     */
    class IPhysicsEngine : public core::ServiceBase {
    public:
        MKT_NODISCARD virtual auto GetBackend() const -> PhysicsBackend = 0;
        MKT_NODISCARD virtual auto GetName() const -> eastl::string_view = 0;

        /** What a world of this engine can enable. None while the backend has no worlds yet. */
        MKT_NODISCARD virtual auto GetCapabilities() const -> PhysicsCapabilityFlags = 0;

        /** Cooks a collider for this backend. Any thread, so loader jobs cook off the world
         * thread. On invalid geometry, returns an empty handle and an error for the inspector.
         * Mesh spans are read during the call and not retained.
         */
        MKT_NODISCARD virtual auto CookShape( const ColliderShapeDescription &description, eastl::string &error ) const -> ShapeHandle = 0;

        /** A world with the capabilities @p description resolves to; null when it cannot. */
        MKT_NODISCARD virtual auto CreateWorld( const PhysicsWorldDescription &description ) -> eastl::unique_ptr<IPhysicsWorld> = 0;

        ~IPhysicsEngine() override = default;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_ENGINE_HH
