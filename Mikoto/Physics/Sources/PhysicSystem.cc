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

#include <EASTL/algorithm.h>

#include <Jolt/Jolt.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Physics/PhysicsWorld.hh>
#include <Physics/PhysicsWorldSystem.hh>
#include <Physics/PhysicSystem.hh>

namespace mikoto::physics {

    PhysicSystem::PhysicSystem( const PhysicServiceCreateInfo & ) {
    }

    auto PhysicSystem::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Initializing PhysicSystem..." );

        try {
            mJoltEngine.Initialize();

#if defined( MIKOTO_ENABLE_PHYSX )
            mPhysXEngine.Initialize();
#endif

#if defined( MIKOTO_ENABLE_BOX2D )
            mBox2DEngine.Initialize();
#endif

#if defined( MIKOTO_ENABLE_BOX3D )
            mBox3DEngine.Initialize();
#endif

            // Before any world exists: every world installs the registered systems.
            PhysicsWorldSystem::Register();

            mIsInitialized = true;
        } catch ( ... ) {
            ShutdownPhysicsEngines();
            throw;
        }
    }

    auto PhysicSystem::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized ) {
            return;
        }

        // The Log comes after so we know the service was
        // initialized before attempting to shut it down
        MKT_CORE_LOGGER_INFO( "Shutting down PhysicService..." );

        // Worlds release their simulations first: SceneManager depends on this service.
        PhysicsWorldSystem::Unregister();
        ShutdownPhysicsEngines();

        mIsInitialized = false;
    }

    auto PhysicSystem::ShutdownPhysicsEngines() -> void {
        // Reverse startup order after worlds release their SDK resources. Engines
        // also clean up partial initialization when startup rolls back.
#if defined( MIKOTO_ENABLE_BOX3D )
        mBox3DEngine.Shutdown();
#endif

#if defined( MIKOTO_ENABLE_BOX2D )
        mBox2DEngine.Shutdown();
#endif

#if defined( MIKOTO_ENABLE_PHYSX )
        mPhysXEngine.Shutdown();
#endif

        mJoltEngine.Shutdown();
    }

    auto PhysicSystem::SetFixedStepRate( const core::u32 stepsPerSecond ) -> void {
        mFixedStepRate = eastl::clamp( stepsPerSecond, kMinFixedStepRate, kMaxFixedStepRate );
    }

    auto PhysicSystem::GetFixedStepRate() const -> core::u32 {
        return mFixedStepRate;
    }

    auto PhysicSystem::GetFixedStep() const -> core::f32 {
        return 1.0f / static_cast<core::f32>( mFixedStepRate );
    }

    auto PhysicSystem::GetJoltEngine() const -> const PhysicsJolt& {
        return mJoltEngine;
    }

#if defined( MIKOTO_ENABLE_PHYSX )
    auto PhysicSystem::GetPhysXEngine() const -> const PhysicsPx& {
        return mPhysXEngine;
    }
#endif

#if defined( MIKOTO_ENABLE_BOX2D )
    auto PhysicSystem::GetBox2DEngine() const -> const PhysicsBox2D& {
        return mBox2DEngine;
    }
#endif

#if defined( MIKOTO_ENABLE_BOX3D )
    auto PhysicSystem::GetBox3DEngine() const -> const PhysicsBox3D& {
        return mBox3DEngine;
    }
#endif
}// namespace mikoto::physics
