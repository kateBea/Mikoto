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

#include <Physics/PhysicsJolt.hh>
#include <Physics/Utility.hh>

#include <Threading/Utility.hh>

namespace mikoto::physics {

    // Route Jolt diagnostics through the engine logger.
    static auto TraceJolt( const char* format, ... ) -> void {
        MKT_BEGIN_PROFILER();

        std::va_list args{};
        va_start( args, format );

        char buffer[1024]{};
        std::vsnprintf( buffer, sizeof( buffer ), format, args );
        va_end( args );

        MKT_CORE_LOGGER_DEBUG( "Jolt Trace {}", buffer );
    }

    PhysicsJolt::~PhysicsJolt() {
        Shutdown();
    }

    auto PhysicsJolt::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( IsInitialized() ) {
            return;
        }

        try {
            // Jolt registers its allocator and factory before constructing scene worlds.
            // https://github.com/jrouwe/JoltPhysics/blob/v5.6.0/HelloWorld/HelloWorld.cpp
            JPH::RegisterDefaultAllocator();
            JPH::Trace = TraceJolt;
            JPH_IF_ENABLE_ASSERTS( JPH::AssertFailed = AssertFailedImpl; )

            mFactory = eastl::make_unique<JPH::Factory>();
            JPH::Factory::sInstance = mFactory.get();
            JPH::RegisterTypes();

            mJobSystem = eastl::make_unique<JPH::JobSystemThreadPool>( JPH::cMaxPhysicsJobs,
                JPH::cMaxPhysicsBarriers, threading::GetThreadConcurrency() );

            mIsInitialized = true;
        } catch ( ... ) {
            Shutdown();
            throw;
        }
    }

    auto PhysicsJolt::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        // Partial initialization also reaches this path, before IsInitialized is true.
        mJobSystem.reset();

        if ( mFactory ) {
            JPH::UnregisterTypes();
            JPH::Factory::sInstance = nullptr;
            mFactory.reset();
        }

        mIsInitialized = false;
    }

    auto PhysicsJolt::GetJobSystem() const -> JPH::JobSystemThreadPool* {
        return mJobSystem.get();
    }
}
