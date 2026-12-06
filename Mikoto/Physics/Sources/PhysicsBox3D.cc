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

#include <cstdint>

#include <Physics/PhysicsBox3D.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/allocator.h>

#include <box3d/base.h>

#include <Core/Profiler.hh>

namespace mikoto::physics {

    static auto AllocateBox3D( std::int32_t bytes, std::int32_t alignment ) -> void* {
        eastl::allocator allocator{ "Physics/Box3D" };
        return allocator.allocate( bytes, alignment, 0 );
    }

    static auto FreeBox3D( void* memory ) -> void {
        eastl::allocator allocator{ "Physics/Box3D" };
        allocator.deallocate( memory, 0 );
    }

    PhysicsBox3D::~PhysicsBox3D() {
        Shutdown();
    }

    auto PhysicsBox3D::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( IsInitialized() ) {
            return;
        }

        // The C API has no SDK object: register aligned engine allocation hooks
        // before any scene creates a world. Startup allocates no simulation storage.
        // https://github.com/erincatto/box3d/blob/v0.1.0/include/box3d/base.h
        b3SetAllocator( AllocateBox3D, FreeBox3D );
        mIsInitialized = true;
    }

    auto PhysicsBox3D::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !IsInitialized() ) {
            return;
        }

        // All scene worlds must be destroyed before changing process-wide hooks.
        b3SetAllocator( nullptr, nullptr );
        mIsInitialized = false;
    }
}

#endif// MIKOTO_ENABLE_BOX3D
