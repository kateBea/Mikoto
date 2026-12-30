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

#ifndef MIKOTO_PHYSICS_JOLT_JOLT_PHYSICS_WORLD_HH
#define MIKOTO_PHYSICS_JOLT_JOLT_PHYSICS_WORLD_HH

#include <EASTL/atomic.h>
#include <EASTL/unique_ptr.h>

#include <Jolt/Jolt.h>
#include <Jolt/Core/JobSystem.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/EPhysicsUpdateError.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsWorld.hh>
#include <Physics/PhysicsWorldDescription.hh>

namespace mikoto::physics::jolt {

    class JoltPhysicsEngine;
    class ContactEventListener;
    class JoltJointSimulation;
    class JoltCharacterSimulation;
    class JoltVehicleSimulation;
    class JoltRagdollSimulation;
    class JoltSoftBodySimulation;
    class JoltBuoyancy;
    class JoltDestruction;
    class JoltDebugDraw;

    /** A scene's Jolt simulation. Actors are Jolt bodies; their handles hold the BodyID's index
     * and sequence number. The features hold the optional parts and reach Jolt through the
     * accessors below.
     */
    class JoltPhysicsWorld final : public IPhysicsWorld {
    public:
        JoltPhysicsWorld( JoltPhysicsEngine &engine, const PhysicsWorldDescription &description, PhysicsCapabilityFlags capabilities );

        auto AbortActors( PhysicsActorBatch &batch ) -> void override;
        auto RemoveActors( eastl::span<const PhysicsActorID> actors ) -> void override;
        auto DestroyActors( eastl::span<const PhysicsActorID> actors ) -> void override;
        auto CommitActors( PhysicsActorBatch &batch, PhysicsActivation activation ) -> void override;
        auto CreateActors( eastl::span<const PhysicsActorDescription> descriptions, eastl::span<PhysicsActorID> actors ) -> void override;

        auto ActivateActor( PhysicsActorID actor ) -> void override;
        auto SetActorMass( PhysicsActorID actor, core::f32 mass ) -> void override;
        auto SetActorTrigger( PhysicsActorID actor, bool trigger ) -> void override;
        auto SetActorLayer( PhysicsActorID actor, core::u32 layer ) -> void override;
        auto SetLayerCollisions( eastl::span<const core::u32> collisions ) -> void override;
        auto SetActorFreezeRotation( PhysicsActorID actor, bool frozen ) -> void override;
        auto SetActorGravityFactor( PhysicsActorID actor, core::f32 factor ) -> void override;
        auto SetActorLinearVelocity( PhysicsActorID actor, const core::float3 &velocity ) -> void override;
        auto SetActorAngularVelocity( PhysicsActorID actor, const core::float3 &velocity ) -> void override;
        auto MoveActorKinematic( PhysicsActorID actor, const PhysicsPose &pose, core::f32 step ) -> void override;
        auto SetActorMaterial( PhysicsActorID actor, core::f32 friction, core::f32 restitution ) -> void override;
        auto SetActorPose( PhysicsActorID actor, const PhysicsPose &pose, PhysicsActivation activation ) -> void override;
        auto SetActorMotion( PhysicsActorID actor, PhysicsMotionType motion, PhysicsActivation activation ) -> void override;
        auto SetActorVelocity( PhysicsActorID actor, const core::float3 &linear, const core::float3 &angular ) -> void override;
        auto SetActorShape( PhysicsActorID actor, const ShapeHandle &shape, bool updateMass, PhysicsActivation activation ) -> void override;
        auto SetActorHeights( PhysicsActorID actor, const ColliderShapeDescription &field, core::uint2 first, core::uint2 end ) -> bool override;

        auto ResetContacts() -> void override;
        auto RestartContactNotifications() -> void override;
        auto SetContactListeners( ContactListeners listeners ) -> void override;
        auto SetIgnoredContactPairs( BodyPairs pairs ) -> bool override;

        auto AddActorForce( PhysicsActorID actor, const core::float3 &force, PhysicsForceMode mode ) -> void override;
        auto AddActorTorque( PhysicsActorID actor, const core::float3 &torque, PhysicsForceMode mode ) -> void override;
        auto OverlapSphere( const core::double3 &center, core::f32 radius, const PhysicsQueryFilter &filter, eastl::vector<core::u64> &userData ) const -> void override;

        auto SetGravity( const core::float3 &gravity ) -> void override;

        auto FinishStep() -> void override;
        auto StartStep( core::f32 step ) -> void override;

        MKT_NODISCARD auto GetCapabilities() const -> PhysicsCapabilityFlags override;

        MKT_NODISCARD auto PrepareActors( eastl::span<const PhysicsActorID> actors ) -> PhysicsActorBatch override;

        MKT_NODISCARD auto GetActorCount() const -> core::usize override;
        MKT_NODISCARD auto GetActorBounds( PhysicsActorID actor ) const -> PhysicsBounds override;
        MKT_NODISCARD auto ReadActor( PhysicsActorID actor, PhysicsActorState &state ) const -> bool override;

        MKT_NODISCARD auto GetContactEvents() -> eastl::vector<ContactEvent> override;
        MKT_NODISCARD auto GetDroppedContactEventCount() const -> core::usize override;

        MKT_NODISCARD auto CastRay( const PhysicsRay &ray, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit override;
        MKT_NODISCARD auto CastSphere( const PhysicsRay &ray, core::f32 radius, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit override;

        MKT_NODISCARD auto GetGravity() const -> core::float3 override;

        MKT_NODISCARD auto IsStepping() const -> bool override;

        // Backend access for the features.
        MKT_NODISCARD auto GetEngine() const -> JoltPhysicsEngine &;
        MKT_NODISCARD auto GetSystem() -> JPH::PhysicsSystem &;
        MKT_NODISCARD auto GetSystem() const -> const JPH::PhysicsSystem &;
        MKT_NODISCARD auto GetBodyInterface() -> JPH::BodyInterface &;
        MKT_NODISCARD auto GetTempAllocator() -> JPH::TempAllocator &;

        /** The length of the last step in seconds; zero before the first one. */
        MKT_NODISCARD auto GetLastStep() const -> core::f32;
        MKT_NODISCARD auto GetContactListener() -> ContactEventListener &;

        /** Without locking: the world's thread, outside a step. */
        MKT_NODISCARD auto GetBody( PhysicsActorID actor ) const -> JPH::Body *;

        MKT_NODISCARD static auto ToBodyID( PhysicsActorID actor ) -> JPH::BodyID;
        MKT_NODISCARD static auto ToActorID( const JPH::BodyID &id ) -> PhysicsActorID;

        ~JoltPhysicsWorld() override;

    protected:
        MKT_NODISCARD auto FindFeature( PhysicsCapabilityFlags capability ) -> PhysicsFeature * override;

    private:
        // [Internal types]
        struct SimulationInfo;

    private:
        // [Internal usage]
        auto UpdateLayer( JPH::Body &body ) -> void;

        /** Makes room for the contacts of the next step, before the last ones fill it. */
        auto GrowContactRoom() -> void;

        auto ReportUpdateErrors( JPH::EPhysicsUpdateError errors ) -> void;

    private:
        JoltPhysicsEngine &mEngine;
        PhysicsCapabilityFlags mCapabilities{};
        core::float3 mGravity{};

        eastl::unique_ptr<SimulationInfo> mSimulation{};

        eastl::unique_ptr<JoltJointSimulation> mJoints{};
        eastl::unique_ptr<JoltCharacterSimulation> mCharacters{};
        eastl::unique_ptr<JoltVehicleSimulation> mVehicles{};
        eastl::unique_ptr<JoltRagdollSimulation> mRagdolls{};
        eastl::unique_ptr<JoltSoftBodySimulation> mSoftBodies{};
        eastl::unique_ptr<JoltBuoyancy> mBuoyancy{};
        eastl::unique_ptr<JoltDestruction> mDestruction{};
        eastl::unique_ptr<JoltDebugDraw> mDebugDraw{};

        // The step between StartStep and FinishStep.
        JPH::JobSystem::Barrier *mStepBarrier{};
        core::f32 mStepDelta{}; /**< of the running step */
        core::f32 mLastStep{};
        JPH::EPhysicsUpdateError mStepErrors{ JPH::EPhysicsUpdateError::None };
        bool mReportedContacts{};
        eastl::atomic<bool> mReportedFull{};// Loader jobs make bodies, too.
    };
}// namespace mikoto::physics::jolt

#endif// MIKOTO_PHYSICS_JOLT_JOLT_PHYSICS_WORLD_HH
