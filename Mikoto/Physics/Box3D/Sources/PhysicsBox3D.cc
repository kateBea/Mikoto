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

#include <Physics/Box3D/PhysicsBox3D.hh>
#include <Physics/PhysicsBackends.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/allocator.h>

#include <box3d/base.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Physics/Box3D/Box3DPhysicsWorld.hh>
#include <Physics/Box3D/Box3DShape.hh>

namespace mikoto::physics {

    // No soft bodies, no vehicles, no buoyancy, and of the joints not those with many parts. Bodies can't
    // be prepared on other threads.
    static constexpr PhysicsCapabilityFlags kBox3DCapabilities{
        PhysicsCapabilityFlagsBits::Simulation3D |
        PhysicsCapabilityFlagsBits::DoublePrecision |
        PhysicsCapabilityFlagsBits::Triggers |
        PhysicsCapabilityFlagsBits::MeshColliders |
        PhysicsCapabilityFlagsBits::HeightFields |
        PhysicsCapabilityFlagsBits::Joints |
        PhysicsCapabilityFlagsBits::SwingJoints |
        PhysicsCapabilityFlagsBits::CharacterControllers |
        PhysicsCapabilityFlagsBits::Ragdolls |
        PhysicsCapabilityFlagsBits::DebugDraw |
        PhysicsCapabilityFlagsBits::Destruction |
        PhysicsCapabilityFlagsBits::Recording |
        PhysicsCapabilityFlagsBits::Deterministic };

    static auto AllocateBox3D( std::int32_t bytes, std::int32_t alignment ) -> void* {
        eastl::allocator allocator{ "Physics/Box3D" };
        return allocator.allocate( bytes, alignment, 0 );
    }

    static auto FreeBox3D( void* memory ) -> void {
        eastl::allocator allocator{ "Physics/Box3D" };
        allocator.deallocate( memory, 0 );
    }

    static auto LogBox3D( const char *message ) -> void {
        MKT_CORE_LOGGER_WARN( "Box3D: {}", message );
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
        b3SetLogFcn( LogBox3D );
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

    auto PhysicsBox3D::GetBackend() const -> PhysicsBackend {
        return PhysicsBackend::eBox3D;
    }

    auto PhysicsBox3D::GetName() const -> eastl::string_view {
        return GetPhysicsBackendName( PhysicsBackend::eBox3D );
    }

    auto PhysicsBox3D::GetCapabilities() const -> PhysicsCapabilityFlags {
        return kBox3DCapabilities;
    }

    auto PhysicsBox3D::CookShape( const ColliderShapeDescription &description, eastl::string &error ) const -> ShapeHandle {
        return Box3DShape::Cook( description, error );
    }

    auto PhysicsBox3D::CreateWorld( const PhysicsWorldDescription &description ) -> eastl::unique_ptr<IPhysicsWorld> {
        MKT_BEGIN_PROFILER();

        if ( !IsInitialized() || !HasCapabilities( kBox3DCapabilities, description.GetRequired() ) ) {
            return nullptr;
        }

        return eastl::make_unique<Box3DPhysicsWorld>( description, description.Resolve( kBox3DCapabilities ) );
    }

    auto CreateBox3DEngine() -> eastl::unique_ptr<IPhysicsEngine> {
        return eastl::make_unique<PhysicsBox3D>();
    }
}

#endif// MIKOTO_ENABLE_BOX3D
