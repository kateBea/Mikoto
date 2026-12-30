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

#ifndef MIKOTO_PHYSICS_JOLT_JOLT_PHYSICS_WORLD_INTERNAL_HH
#define MIKOTO_PHYSICS_JOLT_JOLT_PHYSICS_WORLD_INTERNAL_HH

// Jolt-only: included by the backend's sources, never by the rest of the engine.

#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Jolt/Jolt.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/Character.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/PhysicsStepListener.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Ragdoll/Ragdoll.h>
#include <Jolt/Physics/SoftBody/SoftBodyMotionProperties.h>
#include <Jolt/Physics/SoftBody/SoftBodySharedSettings.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>

#if defined( JPH_DEBUG_RENDERER )
#include <Jolt/Renderer/DebugRendererSimple.h>
#endif

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/ContactEvents.hh>
#include <Physics/Features/PhysicsBuoyancy.hh>
#include <Physics/Features/PhysicsCharacterSimulation.hh>
#include <Physics/Features/PhysicsDebugDraw.hh>
#include <Physics/Features/PhysicsDestruction.hh>
#include <Physics/Features/PhysicsJointSimulation.hh>
#include <Physics/Features/PhysicsRagdollSimulation.hh>
#include <Physics/Features/PhysicsSoftBodySimulation.hh>
#include <Physics/Features/PhysicsVehicleSimulation.hh>
#include <Physics/Jolt/JoltCollisionLayers.hh>
#include <Physics/Jolt/JoltPhysicsEngine.hh>
#include <Physics/Jolt/JoltPhysicsWorld.hh>
#include <Physics/Jolt/JoltShape.hh>

#include <Scene/Wind.hh>

namespace mikoto::physics::jolt {

    // Collision steps per fixed step. Cloth stiffness comes from each body's solver iterations
    // instead, so cloth doesn't make the whole world step twice.
    inline constexpr core::i32 kCollisionSteps{ 1 };

    // Step listeners ( cloth wind, vehicles ) per job: one, so Jolt runs them in parallel.
    inline constexpr core::i32 kStepListenersPerJob{ 1 };

    // Conversions. Jolt is built with double precision ( JPH_DOUBLE_PRECISION ): RVec3 positions
    // are double, directions and rotations float.
    MKT_NODISCARD inline auto ToJolt( const core::double3 &position ) -> JPH::RVec3 {
        return JPH::RVec3{ position.x, position.y, position.z };
    }

    MKT_NODISCARD inline auto ToJolt( const core::float3 &vector ) -> JPH::Vec3 {
        return JPH::Vec3{ vector.x, vector.y, vector.z };
    }

    // glm stores ( w, x, y, z ); Jolt takes ( x, y, z, w ).
    MKT_NODISCARD inline auto ToJolt( const core::quat &rotation ) -> JPH::Quat {
        return JPH::Quat{ rotation.x, rotation.y, rotation.z, rotation.w };
    }

    MKT_NODISCARD inline auto ToDouble3( JPH::RVec3Arg position ) -> core::double3 {
        return core::double3{ position.GetX(), position.GetY(), position.GetZ() };
    }

    MKT_NODISCARD inline auto ToFloat3( JPH::Vec3Arg vector ) -> core::float3 {
        return core::float3{ vector.GetX(), vector.GetY(), vector.GetZ() };
    }

    MKT_NODISCARD inline auto ToQuat( JPH::QuatArg rotation ) -> core::quat {
        return core::quat{ rotation.GetW(), rotation.GetX(), rotation.GetY(), rotation.GetZ() };
    }

    MKT_NODISCARD inline auto ToPose( JPH::RVec3Arg position, JPH::QuatArg rotation ) -> PhysicsPose {
        return PhysicsPose{ .mPosition = ToDouble3( position ), .mRotation = ToQuat( rotation ) };
    }

    MKT_NODISCARD inline auto ToJolt( const PhysicsActivation activation ) -> JPH::EActivation {
        return activation == PhysicsActivation::eActivate ? JPH::EActivation::Activate : JPH::EActivation::DontActivate;
    }

    /** The object layer of a body: sensors must sit in the moving layer to overlap kinematic
     * bodies, even when static.
     */
    MKT_NODISCARD inline auto GetObjectLayer( const JPH::EMotionType motion, const bool trigger, const core::u32 actorLayer ) -> JPH::ObjectLayer {
        return ToObjectLayer( motion == JPH::EMotionType::Static && !trigger ? CollisionLayer::eStatic : CollisionLayer::eMoving, actorLayer );
    }

    class JoltDestruction final : public PhysicsDestruction {
    public:
        explicit JoltDestruction( JoltPhysicsWorld &world );

        auto Watch( PhysicsActorID actor ) -> void override;
        auto Unwatch( PhysicsActorID actor ) -> void override;
        auto Wake( const PhysicsBounds &bounds ) -> void override;

        /** From the contact listener, on the step's jobs. */
        auto Report( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact ) -> void;

        MKT_NODISCARD auto TakeImpacts() -> eastl::vector<PhysicsImpact> override;
        MKT_NODISCARD auto FindStatic( const ShapeHandle &shape, const PhysicsPose &pose, core::f32 distance ) const -> eastl::vector<core::u64> override;

    private:
        MKT_NODISCARD auto IsWatched( const JPH::Body &body ) const -> bool;

    private:
        JoltPhysicsWorld &mWorld;
        eastl::vector<bool> mWatched{}; // by body index; changes only between steps

        std::mutex mMutex{};
        eastl::vector<PhysicsImpact> mImpacts{};
    };

    /**
     * Hears of every contact, from Jolt's jobs. A pile has thousands of them in each step, so the jobs share no lock:
     * what somebody listens to is put aside in one of several lanes, and FinishStep makes the events of it.
     */
    class ContactEventListener final : public JPH::ContactListener {
    public:
        auto OnContactRemoved( const JPH::SubShapeIDPair &pair ) -> void override;
        auto OnContactValidate( const JPH::Body &a, const JPH::Body &b, JPH::RVec3Arg, const JPH::CollideShapeResult & ) -> JPH::ValidateResult override;
        auto OnContactAdded( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact, JPH::ContactSettings &settings ) -> void override;
        auto OnContactPersisted( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact, JPH::ContactSettings &settings ) -> void override;

        // The rest is for the world's thread, between steps.

        /** Tells @p destruction of every contact, too. */
        auto SetDestruction( JoltDestruction *destruction ) -> void { mDestruction = destruction; }

        auto SetListeners( ContactListeners listeners ) -> void;
        auto SetDisabledPairs( BodyPairs pairs ) -> bool;

        auto UpdateCharacterContacts( const eastl::vector<ContactEvent> &previous, const eastl::vector<ContactEvent> &current ) -> void;

        /** A character stands on @p body during the next step. Its weight must not make the body bounce off what lies below. */
        auto AddCarrier( JPH::BodyID body ) -> void;

        auto FinishStep() -> void;
        auto RestartNotifications() -> void;

        auto Clear() -> void;

        MKT_NODISCARD auto GetEvents() -> eastl::vector<ContactEvent>;
        MKT_NODISCARD auto GetDroppedEventCount() const -> core::usize;

    private:
        // [Internal types]
        struct Touch {
            JPH::SubShapeIDPair mPair{};
            ContactEvent mEvent{};
        };

        /** What some of the threads heard in this step. */
        struct Lane {
            std::mutex mMutex{};
            eastl::vector<Touch> mTouches{};
            eastl::vector<JPH::SubShapeIDPair> mRemoved{};
        };

        static constexpr core::usize kLaneCount{ 32 };

    private:
        // [Internal usage]
        auto Report( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact, bool isTrigger ) -> void;

        MKT_NODISCARD auto GetLane() -> Lane &;
        MKT_NODISCARD auto PressesDown( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact ) const -> bool;

    private:
        eastl::array<Lane, kLaneCount> mLanes{};
        eastl::vector<JPH::BodyID> mCarriers{}; /**< that a character stands on; changes only between steps */

        ContactEventBuffer mBuffer{};

        BodyPairs mDisabledPairs{};
        ankerl::unordered_dense::map<JPH::SubShapeIDPair, ContactEvent> mContacts{}; /**< that are in the buffer */
        JoltDestruction *mDestruction{};
    };

    /** Whether two object layers collide: what the bodies are ( kCollisionLayers ) and the
     * project's table of actor layers both have to agree.
     */
    class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
    public:
        /** One row per actor layer, a bit for each layer it collides with. */
        auto SetActorLayers( eastl::span<const core::u32> collisions ) -> void;

        MKT_NODISCARD auto ShouldCollide( JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2 ) const -> bool override;

    private:
        // The bridge sets the project's table before the first body.
        eastl::array<core::u32, kActorLayerCount> mActorLayers{};
    };

    /** Whether an object layer meets a broadphase tree. */
    class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
    public:
        MKT_NODISCARD auto ShouldCollide( JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2 ) const -> bool override;
    };

    /** Maps object layers to broadphase trees. */
    class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
    public:
        MKT_NODISCARD auto GetNumBroadPhaseLayers() const -> core::u32 override;
        MKT_NODISCARD auto GetBroadPhaseLayer( JPH::ObjectLayer inLayer ) const -> JPH::BroadPhaseLayer override;

#if defined( JPH_EXTERNAL_PROFILE ) || defined( JPH_PROFILE_ENABLED )
        MKT_NODISCARD auto GetBroadPhaseLayerName( JPH::BroadPhaseLayer inLayer ) const -> const char * override;
#endif
    };

    struct JoltPhysicsWorld::SimulationInfo {
        // The memory a step works in. It takes more from the heap when this isn't enough.
        eastl::unique_ptr<JPH::TempAllocatorImplWithMallocFallback> mTempAllocator{};

        // These filters and callbacks outlive the physics system that borrows them.
        BPLayerInterfaceImpl mBroadPhaseLayerInterface{};
        ObjectVsBroadPhaseLayerFilterImpl mObjectVsBroadPhaseLayerFilter{};
        ObjectLayerPairFilterImpl mObjectLayerPairFilter{};
        ContactEventListener mContactListener{};
        JPH::PhysicsSystem mPhysicsSystem{};
    };

    /** A batch's BodyID array, which AddBodiesPrepare may reorder, and its AddState. */
    class JoltActorBatchState final : public PhysicsActorBatchState {
    public:
        eastl::vector<JPH::BodyID> mBodies{};
        JPH::BodyInterface::AddState mState{};
    };

    class JoltJointSimulation final : public PhysicsJointSimulation {
    public:
        explicit JoltJointSimulation( JoltPhysicsWorld &world );

        auto DestroyJoint( PhysicsJointID joint ) -> void override;
        auto DestroyChain( PhysicsChainID chain ) -> void override;

        MKT_NODISCARD auto ReadJoint( PhysicsJointID joint, core::f32 &position ) const -> bool override;
        MKT_NODISCARD auto ReadJointForce( PhysicsJointID joint, core::f32 step ) const -> core::f32 override;
        MKT_NODISCARD auto UpdateJoint( PhysicsJointID joint, const PhysicsJointSettings &settings ) -> bool override;
        MKT_NODISCARD auto CreateChain( eastl::span<const PhysicsChainLink> links, core::u64 group ) -> PhysicsChainID override;
        MKT_NODISCARD auto CreateJoint( const PhysicsJointDescription &description, eastl::string &error ) -> PhysicsJointID override;

        ~JoltJointSimulation() override;

    private:
        // [Internal types]
        struct ChainRecord {
            eastl::vector<JPH::BodyID> mSegments{};
            eastl::vector<JPH::Ref<JPH::Constraint>> mLinks{};
        };

    private:
        JoltPhysicsWorld &mWorld;
        core::u64 mNextID{};
        ankerl::unordered_dense::map<core::u64, JPH::Ref<JPH::TwoBodyConstraint>> mJoints{};
        ankerl::unordered_dense::map<core::u64, ChainRecord> mChains{};
    };

    class JoltCharacterSimulation final : public PhysicsCharacterSimulation {
    public:
        explicit JoltCharacterSimulation( JoltPhysicsWorld &world );

        auto DestroyCharacter( PhysicsCharacterID character ) -> void override;
        auto SetCharacterPose( PhysicsCharacterID character, const PhysicsPose &pose ) -> void override;
        auto SetCharacterRotation( PhysicsCharacterID character, const core::quat &rotation ) -> void override;
        auto SetCharacterState( PhysicsCharacterID character, const PhysicsCharacterState &state ) -> void override;
        auto MoveCharacter( PhysicsCharacterID character, const scene::CharacterControllerComponent &settings,
            const PhysicsCharacterMove &move, core::f32 step ) -> void override;

        /** After the solver: rigid characters settle their ground contact. */
        auto FinishStep() -> void;

        MKT_NODISCARD auto ReadCharacter( PhysicsCharacterID character ) const -> PhysicsCharacterState override;
        MKT_NODISCARD auto CreateCharacter( const PhysicsCharacterDescription &description, eastl::string &error ) -> PhysicsCharacterID override;

        ~JoltCharacterSimulation() override;

    private:
        // [Internal types]
        struct CharacterRecord {
            JPH::Ref<JPH::Character> mRigid{};
            JPH::Ref<JPH::CharacterVirtual> mVirtual{};
            core::u32 mLayer{};
            eastl::vector<ContactEvent> mContacts{};
        };

    private:
        JoltPhysicsWorld &mWorld;
        core::u64 mNextID{};
        JPH::CharacterVsCharacterCollisionSimple mCollisions{};
        ankerl::unordered_dense::map<core::u64, CharacterRecord> mCharacters{};
    };

    class JoltVehicleSimulation final : public PhysicsVehicleSimulation {
    public:
        explicit JoltVehicleSimulation( JoltPhysicsWorld &world );

        auto DestroyVehicle( PhysicsVehicleID vehicle ) -> void override;
        auto SetVehicleInput( PhysicsVehicleID vehicle, const scene::VehicleComponent &settings ) -> void override;

        MKT_NODISCARD auto CreateVehicle( PhysicsActorID chassis, const scene::VehicleComponent &settings, eastl::string &error ) -> PhysicsVehicleID override;
        MKT_NODISCARD auto ReadWheelLocalTransform( PhysicsVehicleID vehicle, core::u32 wheel, bool followSpin, core::float4x4 &transform ) const -> bool override;
        MKT_NODISCARD auto ReadVehicleState( PhysicsVehicleID vehicle, PhysicsVehicleState &state ) const -> bool override;

        ~JoltVehicleSimulation() override;

    private:
        // [Internal types]
        struct VehicleRecord {
            JPH::BodyID mChassis{};
            JPH::Ref<JPH::VehicleConstraint> mConstraint{};
            eastl::vector<JPH::BodyID> mWheelBodies{};
            eastl::vector<JPH::Ref<JPH::SixDOFConstraint>> mWheelConstraints{};
            JPH::CollisionGroup mOriginalCollisionGroup{};
            eastl::vector<scene::VehicleWheelDescription> mWheels{};
            bool mIsTracked{};
            core::f32 mDriveGripScale{ 1.0f }; /**< VehicleComponent::mLongitudinalImpulseScale */
        };

    private:
        // [Internal usage]
        /** @param inverseStep Turns the last step's impulses into forces; zero before the first one. */
        static auto ReadConstraintWheels( const VehicleRecord &record, const JPH::Body &chassis, core::f32 inverseStep, PhysicsVehicleState &state ) -> void;
        auto ReadSixDofWheels( const VehicleRecord &record, const JPH::Body &chassis, core::f32 inverseStep, PhysicsVehicleState &state ) const -> void;

        auto Release( VehicleRecord &record ) -> void;
        auto CreateSixDofWheels( VehicleRecord &record, JPH::Body &chassis, const scene::VehicleComponent &settings ) -> bool;

    private:
        JoltPhysicsWorld &mWorld;
        core::u64 mNextID{};
        ankerl::unordered_dense::map<core::u64, VehicleRecord> mVehicles{};
    };

    class JoltRagdollSimulation final : public PhysicsRagdollSimulation {
    public:
        explicit JoltRagdollSimulation( JoltPhysicsWorld &world );

        auto DestroyRagdoll( PhysicsRagdollID ragdoll ) -> void override;
        auto PushRagdoll( PhysicsRagdollID ragdoll, const core::double3 &point, const core::float3 &impulse ) -> void override;
        auto PlaceRagdoll( PhysicsRagdollID ragdoll, eastl::span<const PhysicsPose> poses, eastl::span<const PhysicsPose> previous, core::f32 seconds ) -> void override;
        auto DriveRagdoll( PhysicsRagdollID ragdoll, eastl::span<const PhysicsPose> targets, eastl::span<const core::f32> shares, core::f32 step ) -> void override;

        MKT_NODISCARD auto CreateRagdoll( const PhysicsRagdollDescription &description ) -> PhysicsRagdollID override;
        MKT_NODISCARD auto ReadRagdoll( PhysicsRagdollID ragdoll, eastl::span<PhysicsPose> poses ) const -> bool override;

        ~JoltRagdollSimulation() override;

    private:
        // [Internal usage]
        MKT_NODISCARD auto FindRagdoll( PhysicsRagdollID ragdoll ) const -> JPH::Ragdoll *;

    private:
        JoltPhysicsWorld &mWorld;
        core::u64 mNextID{};
        ankerl::unordered_dense::map<core::u64, JPH::Ref<JPH::Ragdoll>> mRagdolls{};
    };

    class JoltSoftBodySimulation final : public PhysicsSoftBodySimulation {
    public:
        explicit JoltSoftBodySimulation( JoltPhysicsWorld &world );

        auto EndGrab() -> void override;
        auto DestroySoftBody( PhysicsActorID body ) -> void override;
        auto BeginGrab( const PhysicsSoftBodyHit &hit ) -> bool override;
        auto SetGrabTarget( const core::double3 &target ) -> void override;
        auto SetSoftBodyPose( PhysicsActorID body, const PhysicsPose &pose ) -> void override;
        auto SetClothWind( PhysicsActorID body, const PhysicsClothWind &wind ) -> void override;
        auto SetWindField( const scene::WindField &field, const core::double3 &origin ) -> void override;

        /** Before the solver: moves a grabbed particle, wakes cloth the wind reaches ( the rest
         * may sleep ) and restarts each cloth's sub-step count.
         */
        auto PrepareStep( core::f32 step ) -> void;

        /** From one cloth's step listener, before every internal step. */
        auto ApplyClothAerodynamics( core::u64 body, core::f32 step ) -> void;

        MKT_NODISCARD auto IsGrabActive() const -> bool override;
        MKT_NODISCARD auto Pick( const PhysicsRay &ray ) const -> PhysicsSoftBodyHit override;
        MKT_NODISCARD auto ReadSoftBody( PhysicsActorID body, PhysicsSoftBodyState &state ) const -> bool override;
        MKT_NODISCARD auto CreateSoftBody( const PhysicsSoftBodyDescription &description, eastl::string &error ) -> PhysicsActorID override;

        ~JoltSoftBodySimulation() override;

    private:
        // [Internal types]

        // One per cloth: Jolt runs step listeners as separate jobs, so cloths take their wind in
        // parallel. Each touches only its own cloth's particles and record.
        class ClothWindListener final : public JPH::PhysicsStepListener {
        public:
            explicit ClothWindListener( JoltSoftBodySimulation &simulation, core::u64 body );

            auto OnStep( const JPH::PhysicsStepListenerContext &context ) -> void override;

        private:
            JoltSoftBodySimulation &mSimulation;
            core::u64 mBody{};
        };

        struct SoftBodyRecord {
            JPH::Body *mBody{};
            JPH::Ref<JPH::SoftBodySharedSettings> mSettings{};

            // Wind on cloth.
            PhysicsClothWind mWind{};
            eastl::vector<core::float4> mForces{};
            eastl::unique_ptr<ClothWindListener> mListener{};// cloth only; Jolt keeps its address

            core::u32 mSubStep{};// internal steps taken in this fixed step
            bool mInWind{};// the wind field reaches the cloth's bounds

            bool mCloth{};
        };

        struct Grab {
            JPH::BodyID mBody{};
            core::u32 mParticle{};
            core::f32 mInverseMass{};
            core::double3 mTarget{};
        };

    private:
        JoltPhysicsWorld &mWorld;
        scene::WindField mField{};
        core::double3 mOrigin{};
        Grab mGrab{};
        ankerl::unordered_dense::map<core::u64, SoftBodyRecord> mBodies{};
    };

    class JoltBuoyancy final : public PhysicsBuoyancy {
    public:
        explicit JoltBuoyancy( JoltPhysicsWorld &world );

        auto ApplyBuoyancy( PhysicsActorID actor, const PhysicsBuoyancyInput &input ) -> void override;

    private:
        JoltPhysicsWorld &mWorld;
    };

    class JoltDebugDraw final : public PhysicsDebugDraw {
    public:
        explicit JoltDebugDraw( JoltPhysicsWorld &world );

        auto Draw( IPhysicsDebugRenderer &renderer, const PhysicsDebugDrawSettings &settings, const core::double3 &camera ) -> void override;

    private:
        JoltPhysicsWorld &mWorld;
    };

#if defined( JPH_DEBUG_RENDERER )
    /** Forwards Jolt's debug drawing to a Mikoto IPhysicsDebugRenderer. One per process:
     * Jolt keeps a single debug renderer instance.
     */
    class JoltDebugRendererAdapter final : public JPH::DebugRendererSimple {
    public:
        auto Bind( IPhysicsDebugRenderer *target ) -> void;

        auto DrawLine( JPH::RVec3Arg from, JPH::RVec3Arg to, JPH::ColorArg color ) -> void override;
        auto DrawText3D( JPH::RVec3Arg position, const std::string_view &text, JPH::ColorArg color, float height ) -> void override;
        auto DrawTriangle( JPH::RVec3Arg a, JPH::RVec3Arg b, JPH::RVec3Arg c, JPH::ColorArg color, ECastShadow castShadow ) -> void override;

    private:
        IPhysicsDebugRenderer *mTarget{};
    };
#else
    class JoltDebugRendererAdapter final {};
#endif
}// namespace mikoto::physics::jolt

#endif// MIKOTO_PHYSICS_JOLT_JOLT_PHYSICS_WORLD_INTERNAL_HH
