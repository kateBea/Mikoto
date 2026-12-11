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

// Shared by the PhysicsWorld*.cc translation units only: the Jolt layer setup,
// listeners and filters the features use. Not part of the physics module API.

#ifndef MIKOTO_PHYSICS_SOURCES_PHYSICS_WORLD_INTERNAL_HH
#define MIKOTO_PHYSICS_SOURCES_PHYSICS_WORLD_INTERNAL_HH

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <tuple>

#include <EASTL/algorithm.h>
#include <EASTL/memory.h>
#include <EASTL/sort.h>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/gtx/matrix_decompose.hpp>

// Jolt requires its top-level header before the rest of its headers.
#include <Jolt/Jolt.h>

#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/ConeConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/GearConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PathConstraint.h>
#include <Jolt/Physics/Constraints/PathConstraintPathHermite.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/PulleyConstraint.h>
#include <Jolt/Physics/Constraints/RackAndPinionConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsStepListener.h>
#include <Jolt/Physics/SoftBody/SoftBodyCreationSettings.h>
#include <Jolt/Physics/SoftBody/SoftBodyMotionProperties.h>
#include <Jolt/Physics/SoftBody/SoftBodyShape.h>
#include <Jolt/Physics/Vehicle/MotorcycleController.h>
#include <Jolt/Physics/Vehicle/TrackedVehicleController.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>

#include <Animation/AnimationWorld.hh>
#include <Animation/Animator.hh>

#include <Assets/ImageProcessing.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Memory/Allocator.hh>

#include <Physics/PhysicsWorld.hh>
#include <Physics/PhysicSystem.hh>
#include <Physics/RayCast.hh>
#include <Physics/Utility.hh>

#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/Core/PhysicsDebugRenderer.hh>
#include <Renderer/Core/TerrainGeneration.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scene/Utility.hh>

#include <Threading/Utility.hh>

namespace mikoto::physics {


    // Jolt invokes listeners on worker threads. Consumers drain events on the main thread.
    // Jolt callbacks only collect data under a lock. Script dispatch happens later
    // on the engine thread, after the solver and transform synchronization finish.
    class ContactEventListener final : public JPH::ContactListener {
    public:
        auto OnContactRemoved( const JPH::SubShapeIDPair &pair ) -> void override;
        auto SetDisabledPairs( std::set<std::pair<core::u64, core::u64>> pairs ) -> bool;
        auto OnContactValidate( const JPH::Body &a, const JPH::Body &b, JPH::RVec3Arg, const JPH::CollideShapeResult & ) -> JPH::ValidateResult override;
        auto OnContactAdded( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact, JPH::ContactSettings &settings ) -> void override;

        auto UpdateCharacterContacts( const eastl::vector<ContactEvent> &previous, const eastl::vector<ContactEvent> &current ) -> void;

        auto FinishStep() -> void;
        auto RestartNotifications() -> void;
        
        MKT_NODISCARD auto GetEvents() -> eastl::vector<ContactEvent>;
        MKT_NODISCARD auto GetDroppedEventCount() const -> core::usize;

        auto Clear() -> void;

    private:
        mutable std::mutex mMutex{};

        ContactEventBuffer mBuffer{};

        std::set<std::pair<core::u64, core::u64>> mDisabledPairs{};
        ankerl::unordered_dense::map<JPH::SubShapeIDPair, ContactEvent> mContacts{};
    };

    /// Class that determines if two object layers can collide
    class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
    public:
        MKT_NODISCARD auto ShouldCollide( JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2 ) const -> bool override;
    };

    /// Class that determines if an object layer can collide with a broadphase layer
    class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
    public:
        MKT_NODISCARD auto ShouldCollide( JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2 ) const -> bool override;
    };

    // BroadPhaseLayerInterface implementation
    // This defines a mapping between object and broadphase layers.
    class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
    public:
        MKT_NODISCARD auto GetNumBroadPhaseLayers() const -> core::u32 override;
        MKT_NODISCARD auto GetBroadPhaseLayer( JPH::ObjectLayer inLayer ) const -> JPH::BroadPhaseLayer override;

#if defined( JPH_EXTERNAL_PROFILE ) || defined( JPH_PROFILE_ENABLED )
        MKT_NODISCARD auto GetBroadPhaseLayerName( JPH::BroadPhaseLayer inLayer ) const -> const char * override;
#endif// JPH_EXTERNAL_PROFILE || JPH_PROFILE_ENABLED

    };

    // For debug
    class DebugBodyActivationListener final : public JPH::BodyActivationListener {
    public:
        auto OnBodyActivated( const JPH::BodyID &inBodyID, JPH::uint64 inBodyUserData ) -> void override;
        auto OnBodyDeactivated( const JPH::BodyID &inBodyID, JPH::uint64 inBodyUserData ) -> void override;
    };

    // Collision steps per fixed step while cloth simulates: light cloth needs a finer
    // collision rate than rigid bodies (1/120 s at the default 60 Hz step).
    static constexpr core::i32 kClothCollisionSteps{ 2 };
    static constexpr core::i32 kRigidCollisionSteps{ 1 };

    class PhysicsWorld::ClothWindListener final : public JPH::PhysicsStepListener {
    public:
        explicit ClothWindListener( PhysicsWorld &world )
            : mWorld{ world } {
        }

        auto SetEnabled( bool enabled ) -> void {
            mEnabled = enabled;
        }

        // Runs before every internal step, so wind is spread over the step instead of
        // applied as one large kick per frame.
        auto OnStep( const JPH::PhysicsStepListenerContext &context ) -> void override {
            if ( mEnabled ) {
                mWorld.ApplyClothAerodynamics( context.mDeltaTime );
            }
        }

    private:
        PhysicsWorld &mWorld;
        bool mEnabled{};
    };

    struct PhysicsWorld::SimulationInfo {
        eastl::unique_ptr<JPH::TempAllocatorImpl> mTempAllocator{};

        // These filters and callbacks outlive the physics system that borrows them.
        BPLayerInterfaceImpl mBroadPhaseLayerInterface{};
        ObjectVsBroadPhaseLayerFilterImpl mObjectVsBroadPhaseLayerFilter{};
        ObjectLayerPairFilterImpl mObjectLayerPairFilter{};
        ContactEventListener mContactListener{};
        DebugBodyActivationListener mBodyActivationListener{};
        JPH::PhysicsSystem mPhysicsSystem{};
        JPH::BodyInterface *mBodyInterface{};
    };

    class SoftBodyPickFilter final : public JPH::BodyFilter {
    public:
        MKT_NODISCARD auto ShouldCollideLocked( const JPH::Body &body ) const -> bool override {
            return !body.IsSensor();
        }
    };

#ifdef JPH_DEBUG_RENDERER
    class PhysicsDebugSelectionFilter final : public JPH::BodyDrawFilter {
    public:
        explicit PhysicsDebugSelectionFilter( core::u64 entity ) 
            : mEntity{ entity } {}

        MKT_NODISCARD auto ShouldDraw( const JPH::Body &body ) const -> bool override {
            return mEntity != 0 && body.GetUserData() == mEntity;
        }

    private:
        core::u64 mEntity{};
    };

#endif



    // Collision layers and contact callbacks belong to the Jolt backend.
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_SOURCES_PHYSICS_WORLD_INTERNAL_HH
