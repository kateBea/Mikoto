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
#include <EASTL/span.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Physics/PhysicSystem.hh>
#include <Physics/PhysicsBackends.hh>
#include <Physics/PhysicsWorldSystem.hh>

namespace mikoto::physics {

    static auto CreateEngine( const PhysicsBackend backend ) -> eastl::unique_ptr<IPhysicsEngine> {
        switch ( backend ) {
            case PhysicsBackend::eJolt:
                return CreateJoltEngine();
#if defined( MIKOTO_ENABLE_PHYSX )
            case PhysicsBackend::ePhysX:
                return CreatePhysXEngine();
#endif
#if defined( MIKOTO_ENABLE_BOX3D )
            case PhysicsBackend::eBox3D:
                return CreateBox3DEngine();
#endif
#if defined( MIKOTO_ENABLE_BOX2D )
            case PhysicsBackend::eBox2D:
                return CreateBox2DEngine();
#endif
            default:
                return nullptr;
        }
    }

    PhysicSystem::PhysicSystem( const PhysicServiceCreateInfo & ) {
    }

    PhysicSystem::~PhysicSystem() {
        ShutdownEngines();
    }

    auto PhysicSystem::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Initializing PhysicSystem..." );

        // Before any world exists: every world installs the registered systems. Engines start
        // when the first world asks for them.
        PhysicsWorldSystem::Register();
        mIsInitialized = true;
    }

    auto PhysicSystem::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Shutting down PhysicService..." );

        // Worlds release their simulations first:
        // SceneManager depends on this service.
        PhysicsWorldSystem::Unregister();
        ShutdownEngines();
        mIsInitialized = false;
    }

    auto PhysicSystem::ShutdownEngines() -> void {
        // Reverse table order, after every world released its engine's resources.
        for ( auto index{ kPhysicsBackendCount }; index-- > 0; ) {
            if ( mEngines[index] ) {
                mEngines[index]->Shutdown();
                mEngines[index].reset();
            }
        }

        mFailed = {};
    }

    auto PhysicSystem::GetEngine( const PhysicsBackend backend ) -> IPhysicsEngine * {
        const auto index{ static_cast<core::usize>( backend ) };

        if ( index >= kPhysicsBackendCount || mFailed[index] ) {
            return nullptr;
        }

        if ( !mEngines[index] ) {
            mEngines[index] = CreateEngine( backend );

            if ( !mEngines[index] ) {
                return nullptr;
            }
        }

        if ( !mEngines[index]->IsInitialized() ) {
            try {
                mEngines[index]->Initialize();
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Physics: {} could not start: {}", GetPhysicsBackendName( backend ), error.what() );
                mEngines[index].reset();
                mFailed[index] = true;
                return nullptr;
            }
        }

        return mEngines[index].get();
    }

    auto PhysicSystem::RequestEngine( const PhysicsWorldDescription &description ) -> IPhysicsEngine * {
        MKT_BEGIN_PROFILER();

        const auto able = [&]( const PhysicsBackend backend ) -> IPhysicsEngine * {
            auto *engine{ GetEngine( backend ) };
            return engine && HasCapabilities( engine->GetCapabilities(), description.GetRequired() ) ? engine : nullptr;
        };

        if ( const auto &backend{ description.GetBackend() } ) {
            if ( auto *engine{ able( *backend ) } ) {
                return engine;
            }

            MKT_CORE_LOGGER_ERROR( "Physics: {} is not built or cannot simulate this scene's required capabilities.", GetPhysicsBackendName( *backend ) );
            return nullptr;
        }

        const auto order{ description.GetDimension() == PhysicsDimension::e2D ? eastl::span<const PhysicsBackend>{ kAutomaticOrder2D }
                                                                               : eastl::span<const PhysicsBackend>{ kAutomaticOrder3D } };

        for ( const auto backend: order ) {
            if ( auto *engine{ able( backend ) } ) {
                return engine;
            }
        }

        MKT_CORE_LOGGER_ERROR( "Physics: no engine built here can simulate this scene's required capabilities." );
        return nullptr;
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
}// namespace mikoto::physics
