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

#ifndef MIKOTO_PHYSICS_PHYSIC_SYSTEM_HH
#define MIKOTO_PHYSICS_PHYSIC_SYSTEM_HH

#include <EASTL/unique_ptr.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>

#include <Physics/PhysicsJolt.hh>
#include <Physics/PhysicsWorld.hh>

#if defined( MIKOTO_ENABLE_PHYSX )
#include <Physics/PhysicsPx.hh>
#endif

#if defined( MIKOTO_ENABLE_BOX2D )
#include <Physics/PhysicsBox2D.hh>
#endif

#if defined( MIKOTO_ENABLE_BOX3D )
#include <Physics/PhysicsBox3D.hh>
#endif

#include <Renderer/Core/PhysicsDebugRenderer.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::physics {

    struct PhysicServiceCreateInfo {
        core::u32 mMaxBodies{ 1024 }; // Max simulation bodies
    };

    class PhysicSystem final : public core::ISubsystem, public core::Singleton<PhysicSystem> {
    public:
        explicit PhysicSystem(const PhysicServiceCreateInfo& options);

        auto Initialize() -> void override;
        auto Shutdown() -> void override;
        auto Update(float dt) -> void override;

        auto SetSimulationTarget( scene::World* scene ) -> void;
        auto RemovePhysicsWorld( scene::World* scene ) -> void;

        MKT_NODISCARD auto GetDebugRenderer() const -> renderer::PhysicsDebugRenderer*;
        MKT_NODISCARD auto GetDebugRendererSimple() const -> renderer::PhysicsDebugRendererSimple*;

        MKT_NODISCARD auto CreatePhysicsWorld(const PhysicsWorldCreateInfo& spec) -> PhysicsWorld*;
        /** Borrows an engine owned by this service; scene worlds must not outlive it. */
        MKT_NODISCARD auto GetJoltEngine() const -> const PhysicsJolt&;

#if defined( MIKOTO_ENABLE_PHYSX )
        MKT_NODISCARD auto GetPhysXEngine() const -> const PhysicsPx&;
#endif

#if defined( MIKOTO_ENABLE_BOX2D )
        MKT_NODISCARD auto GetBox2DEngine() const -> const PhysicsBox2D&;
#endif

#if defined( MIKOTO_ENABLE_BOX3D )
        MKT_NODISCARD auto GetBox3DEngine() const -> const PhysicsBox3D&;
#endif

        MKT_NODISCARD auto GetSimulationTarget() const -> scene::World *;

        ~PhysicSystem() override = default;

    private:
        auto InitializeDebugRenderer() -> void;
        auto ShutdownPhysicsEngines() -> void;

        PhysicsWorld* mActiveWorld{};

        PhysicsJolt mJoltEngine{};

#if defined( MIKOTO_ENABLE_PHYSX )
        PhysicsPx mPhysXEngine{};
#endif

#if defined( MIKOTO_ENABLE_BOX2D )
        PhysicsBox2D mBox2DEngine{};
#endif

#if defined( MIKOTO_ENABLE_BOX3D )
        PhysicsBox3D mBox3DEngine{};
#endif

        eastl::unique_ptr<renderer::PhysicsDebugRenderer> mPhysicsDebugRenderer{};
        eastl::unique_ptr<renderer::PhysicsDebugRendererSimple> mPhysicsDebugRendererSimple{};

        ankerl::unordered_dense::map<scene::World*, eastl::unique_ptr<PhysicsWorld>> mWorlds{};
    };
}

#endif// MIKOTO_PHYSICS_PHYSIC_SYSTEM_HH
