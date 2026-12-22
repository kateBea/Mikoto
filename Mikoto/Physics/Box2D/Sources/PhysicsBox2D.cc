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

#include <cstddef>

#include <Physics/Box2D/PhysicsBox2D.hh>
#include <Physics/PhysicsBackends.hh>

#if defined( MIKOTO_ENABLE_BOX2D )

#include <EASTL/allocator.h>

#include <box2d/base.h>

#include <Core/Profiler.hh>

#include <Physics/Box2D/Box2DPhysicsWorld.hh>
#include <Physics/Box2D/Box2DShape.hh>

namespace mikoto::physics {

    static auto AllocateBox2D( std::size_t bytes, int alignment ) -> void* {
        eastl::allocator allocator{ "Physics/Box2D" };
        return allocator.allocate( bytes, alignment, 0 );
    }

    static auto FreeBox2D( void* memory, std::size_t bytes ) -> void {
        eastl::allocator allocator{ "Physics/Box2D" };
        allocator.deallocate( memory, bytes );
    }

    PhysicsBox2D::~PhysicsBox2D() {
        Shutdown();
    }

    auto PhysicsBox2D::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( IsInitialized() ) {
            return;
        }

        // The C API has no SDK object: register aligned engine allocation hooks
        // before any scene creates a world. Startup allocates no simulation storage.
        // https://github.com/erincatto/box2d/blob/v3.2.0/include/box2d/base.h
        b2SetAllocator( AllocateBox2D, FreeBox2D );
        mIsInitialized = true;
    }

    auto PhysicsBox2D::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !IsInitialized() ) {
            return;
        }

        // All scene worlds must be destroyed before changing process-wide hooks.
        b2SetAllocator( nullptr, nullptr );
        mIsInitialized = false;
    }

    auto PhysicsBox2D::GetBackend() const -> PhysicsBackend {
        return PhysicsBackend::eBox2D;
    }

    auto PhysicsBox2D::GetName() const -> eastl::string_view {
        return GetPhysicsBackendName( PhysicsBackend::eBox2D );
    }

    // Characters, vehicles, soft bodies and the joints of three dimensions are Jolt's.
    auto PhysicsBox2D::GetCapabilities() const -> PhysicsCapabilityFlags {
        return PhysicsCapabilityFlagsBits::Simulation2D | PhysicsCapabilityFlagsBits::Triggers |
               PhysicsCapabilityFlagsBits::Joints | PhysicsCapabilityFlagsBits::DebugDraw;
    }

    auto PhysicsBox2D::CookShape( const ColliderShapeDescription &description, eastl::string &error ) const -> ShapeHandle {
        return Box2DShape::Cook( description, error );
    }

    auto PhysicsBox2D::CreateWorld( const PhysicsWorldDescription &description ) -> eastl::unique_ptr<IPhysicsWorld> {
        MKT_BEGIN_PROFILER();

        if ( !IsInitialized() || !HasCapabilities( GetCapabilities(), description.GetRequired() ) ) {
            return nullptr;
        }

        return eastl::make_unique<Box2DPhysicsWorld>( description, description.Resolve( GetCapabilities() ) );
    }

    auto CreateBox2DEngine() -> eastl::unique_ptr<IPhysicsEngine> {
        return eastl::make_unique<PhysicsBox2D>();
    }

}

#endif// MIKOTO_ENABLE_BOX2D
