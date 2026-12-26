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

#include <cstdarg>
#include <cstdio>

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Physics/PhysicsSettings.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Physics/Jolt/JoltPhysicsEngine.hh>
#include <Physics/PhysicsBackends.hh>
#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>
#include <Physics/Jolt/JoltShape.hh>
#include <Physics/Jolt/JoltUtility.hh>

#include <Threading/Utility.hh>

namespace mikoto::physics::jolt {

    // Jolt's debug renderer exists only when Jolt is built with it; the vcpkg package enables
    // it for Debug and Release but not RelWithDebInfo.
#if defined( JPH_DEBUG_RENDERER )
    static constexpr PhysicsCapabilityFlags kJoltDebugDraw{ PhysicsCapabilityFlagsBits::DebugDraw };
#else
    static constexpr PhysicsCapabilityFlags kJoltDebugDraw{ PhysicsCapabilityFlagsBits::None };
#endif

    // Everything but 2D, which Jolt does not do, and GPU simulation, which Mikoto builds
    // without ( no Jolt compute, as in the vcpkg overlay port ).
    static constexpr PhysicsCapabilityFlags kJoltCapabilities{
        PhysicsCapabilityFlagsBits::Simulation3D |
        PhysicsCapabilityFlagsBits::DoublePrecision |
        PhysicsCapabilityFlagsBits::Triggers |
        PhysicsCapabilityFlagsBits::MeshColliders |
        PhysicsCapabilityFlagsBits::HeightFields |
        PhysicsCapabilityFlagsBits::Joints |
        PhysicsCapabilityFlagsBits::SwingJoints |
        PhysicsCapabilityFlagsBits::AdvancedJoints |
        PhysicsCapabilityFlagsBits::CharacterControllers |
        PhysicsCapabilityFlagsBits::Vehicles |
        PhysicsCapabilityFlagsBits::Ragdolls |
        PhysicsCapabilityFlagsBits::SoftBodies |
        PhysicsCapabilityFlagsBits::Cloth |
        PhysicsCapabilityFlagsBits::Buoyancy |
        PhysicsCapabilityFlagsBits::BackgroundBatchInsert |
        PhysicsCapabilityFlagsBits::Destruction |
        kJoltDebugDraw };

    // Route Jolt diagnostics through the engine logger.
    static auto TraceJolt( const char *format, ... ) -> void {
        MKT_BEGIN_PROFILER();

        std::va_list args{};
        va_start( args, format );

        char buffer[1024]{};
        std::vsnprintf( buffer, sizeof( buffer ), format, args );
        va_end( args );

        MKT_CORE_LOGGER_DEBUG( "Jolt Trace {}", buffer );
    }

    JoltPhysicsEngine::JoltPhysicsEngine() = default;

    JoltPhysicsEngine::~JoltPhysicsEngine() {
        Shutdown();
    }

    auto JoltPhysicsEngine::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( IsInitialized() ) {
            return;
        }

        try {
            // Jolt registers its allocator and factory before constructing scene worlds.
            // https://github.com/jrouwe/JoltPhysics/blob/v5.7.0/HelloWorld/HelloWorld.cpp
            JPH::RegisterDefaultAllocator();
            JPH::Trace = TraceJolt;
            JPH_IF_ENABLE_ASSERTS( JPH::AssertFailed = AssertFailedImpl; )

            mFactory = eastl::make_unique<JPH::Factory>();
            JPH::Factory::sInstance = mFactory.get();
            JPH::RegisterTypes();

            mJobSystem = eastl::make_unique<JPH::JobSystemThreadPool>( JPH::cMaxPhysicsJobs,
                JPH::cMaxPhysicsBarriers, threading::GetThreadConcurrency() );

#if defined( JPH_DEBUG_RENDERER )
            mDebugRenderer = eastl::make_unique<JoltDebugRendererAdapter>();
#endif

            mIsInitialized = true;
        } catch ( ... ) {
            Shutdown();
            throw;
        }
    }

    auto JoltPhysicsEngine::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        // Partial initialization also reaches this path, before IsInitialized is true.
        mDebugRenderer.reset();
        mJobSystem.reset();

        if ( mFactory ) {
            JPH::UnregisterTypes();
            JPH::Factory::sInstance = nullptr;
            mFactory.reset();
        }

        mIsInitialized = false;
    }

    auto JoltPhysicsEngine::GetBackend() const -> PhysicsBackend {
        return PhysicsBackend::eJolt;
    }

    auto JoltPhysicsEngine::GetName() const -> eastl::string_view {
        return GetPhysicsBackendName( PhysicsBackend::eJolt );
    }

    auto JoltPhysicsEngine::GetCapabilities() const -> PhysicsCapabilityFlags {
        return kJoltCapabilities;
    }

    auto JoltPhysicsEngine::CookShape( const ColliderShapeDescription &description, eastl::string &error ) const -> ShapeHandle {
        return JoltShape::Cook( description, error );
    }

    auto JoltPhysicsEngine::CreateWorld( const PhysicsWorldDescription &description ) -> eastl::unique_ptr<IPhysicsWorld> {
        MKT_BEGIN_PROFILER();

        if ( !IsInitialized() || !HasCapabilities( kJoltCapabilities, description.GetRequired() ) ) {
            return nullptr;
        }

        return eastl::make_unique<JoltPhysicsWorld>( *this, description, description.Resolve( kJoltCapabilities ) );
    }

    auto JoltPhysicsEngine::GetJobSystem() const -> JPH::JobSystemThreadPool * {
        return mJobSystem.get();
    }

    auto JoltPhysicsEngine::GetDebugRenderer() const -> JoltDebugRendererAdapter * {
        return mDebugRenderer.get();
    }
}// namespace mikoto::physics::jolt

namespace mikoto::physics {

    auto CreateJoltEngine() -> eastl::unique_ptr<IPhysicsEngine> {
        return eastl::make_unique<jolt::JoltPhysicsEngine>();
    }
}// namespace mikoto::physics
