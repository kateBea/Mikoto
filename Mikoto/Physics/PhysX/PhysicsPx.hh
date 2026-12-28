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

#ifndef MIKOTO_PHYSICS_PHYSICS_PX_HH
#define MIKOTO_PHYSICS_PHYSICS_PX_HH

#if defined( MIKOTO_ENABLE_PHYSX )

#include <PxPhysics.h>
#include <extensions/PxDefaultErrorCallback.h>
#include <foundation/PxAllocatorCallback.h>
#include <foundation/PxFoundation.h>

#include <Physics/PhysicsEngine.hh>

namespace mikoto::physics {

    /** Takes PhysX's memory from the engine's heap, so that it is listed with everything else. */
    class PhysicsPxAllocator final : public physx::PxAllocatorCallback {
    public:
        auto allocate( size_t size, const char *typeName, const char *file, int line ) -> void * override;
        auto deallocate( void *block ) -> void override;
    };

    /** Owns the PhysX foundation and SDK; scene worlds must shut down first. */
    class PhysicsPx final : public IPhysicsEngine {
    public:
        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        MKT_NODISCARD auto GetBackend() const -> PhysicsBackend override;
        MKT_NODISCARD auto GetName() const -> eastl::string_view override;

        /** No worlds yet: no capabilities, no shapes, no worlds. */
        MKT_NODISCARD auto GetCapabilities() const -> PhysicsCapabilityFlags override;
        MKT_NODISCARD auto CookShape( const ColliderShapeDescription &description, eastl::string &error ) const -> ShapeHandle override;
        MKT_NODISCARD auto CreateWorld( const PhysicsWorldDescription &description ) -> eastl::unique_ptr<IPhysicsWorld> override;

        /** Borrows the PhysX SDK until Shutdown; nullptr before initialization. */
        MKT_NODISCARD auto GetPhysics() const -> physx::PxPhysics*;

        ~PhysicsPx() override;

    private:
        PhysicsPxAllocator mAllocator{};
        physx::PxDefaultErrorCallback mErrorCallback{};
        physx::PxFoundation* mFoundation{};
        physx::PxPhysics* mPhysics{};
    };
}

#endif// MIKOTO_ENABLE_PHYSX

#endif// MIKOTO_PHYSICS_PHYSICS_PX_HH
