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

#include <Physics/PhysX/PhysicsPx.hh>
#include <Physics/PhysicsBackends.hh>

#if defined( MIKOTO_ENABLE_PHYSX )

#include <common/PxTolerancesScale.h>
#include <foundation/PxPhysicsVersion.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Memory/HeapAllocator.hh>

namespace mikoto::physics {

    // PhysX wants 16 bytes of alignment, which every block of the heap has.
    auto PhysicsPxAllocator::allocate( const size_t size, const char *, const char *, int ) -> void * {
        const memory::AllocationScope memoryOwner{ "Physics/PhysX" };
        return ::operator new[]( size );
    }

    auto PhysicsPxAllocator::deallocate( void *block ) -> void {
        ::operator delete[]( block );
    }

    PhysicsPx::~PhysicsPx() {
        Shutdown();
    }

    auto PhysicsPx::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( IsInitialized() ) {
            return;
        }

        try {
            // The foundation borrows these callbacks until after the SDK is released.
            // https://github.com/NVIDIA-Omniverse/PhysX/blob/ovphysx-0.5.11/physx/snippets/snippethelloworld/SnippetHelloWorld.cpp
            mFoundation = PxCreateFoundation( PX_PHYSICS_VERSION, mAllocator, mErrorCallback );
            if ( !mFoundation ) {
                MKT_THROW_RUNTIME_ERROR( "Could not initialize the PhysX foundation." );
            }

            mPhysics = PxCreatePhysics( PX_PHYSICS_VERSION, *mFoundation, physx::PxTolerancesScale{} );
            if ( !mPhysics ) {
                MKT_THROW_RUNTIME_ERROR( "Could not initialize the PhysX SDK." );
            }

            mIsInitialized = true;
        } catch ( ... ) {
            Shutdown();
            throw;
        }
    }

    auto PhysicsPx::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        // Release partial setup too: Initialize may fail before setting the service flag.
        if ( mPhysics ) {
            mPhysics->release();
            mPhysics = nullptr;
        }

        if ( mFoundation ) {
            mFoundation->release();
            mFoundation = nullptr;
        }

        mIsInitialized = false;
    }

    auto PhysicsPx::GetPhysics() const -> physx::PxPhysics* {
        return mPhysics;
    }

    auto PhysicsPx::GetBackend() const -> PhysicsBackend {
        return PhysicsBackend::ePhysX;
    }

    auto PhysicsPx::GetName() const -> eastl::string_view {
        return GetPhysicsBackendName( PhysicsBackend::ePhysX );
    }

    auto PhysicsPx::GetCapabilities() const -> PhysicsCapabilityFlags {
        return PhysicsCapabilityFlagsBits::None;
    }

    auto PhysicsPx::CookShape( const ColliderShapeDescription &, eastl::string &error ) const -> ShapeHandle {
        error = "PhysX has no physics worlds yet.";
        return {};
    }

    auto PhysicsPx::CreateWorld( const PhysicsWorldDescription & ) -> eastl::unique_ptr<IPhysicsWorld> {
        return nullptr;
    }

    auto CreatePhysXEngine() -> eastl::unique_ptr<IPhysicsEngine> {
        return eastl::make_unique<PhysicsPx>();
    }

}

#endif// MIKOTO_ENABLE_PHYSX
