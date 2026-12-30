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

#ifndef MIKOTO_PHYSICS_BOX3D_PHYSICS_WORLD_HH
#define MIKOTO_PHYSICS_BOX3D_PHYSICS_WORLD_HH

#if defined( MIKOTO_ENABLE_BOX3D )

#include <future>

#include <EASTL/array.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <box3d/box3d.h>

#include <Physics/Box3D/Box3DCharacters.hh>
#include <Physics/Box3D/Box3DDebugDraw.hh>
#include <Physics/Box3D/Box3DDestruction.hh>
#include <Physics/Box3D/Box3DJoints.hh>
#include <Physics/Box3D/Box3DRagdolls.hh>
#include <Physics/Box3D/Box3DRecording.hh>
#include <Physics/PhysicsWorld.hh>
#include <Physics/PhysicsWorldDescription.hh>

namespace mikoto::physics {

    /** What a shape belongs to: characters walk through ragdolls. */
    enum class Box3DShapeGroup : core::u8 {
        eActor,
        eCharacter,
        eRagdoll
    };

    /** Whose a shape is. */
    struct Box3DShapeOwner {
        PhysicsActorID mActor{};
        core::u64 mUserData{};
        core::u32 mLayer{};
        Box3DShapeGroup mGroup{ Box3DShapeGroup::eActor };
    };

    /** What a query of the engine's own sees; everything by default. Triggers are never hit. */
    struct Box3DQueryFilter {
        /** The scene's own conditions, if it has any. */
        const PhysicsQueryFilter *mScene{};
        b3QueryFilter mLayers{
            .categoryBits = ~core::u64{},
            .maskBits = ~core::u64{},
        };
        b3BodyId mIgnored{};
    };

    /** A 3D scene's simulation on Box3D. Bodies are created disabled and enabled on commit, and only on
     * the world's thread, as Box3D has neither batches nor a way to prepare bodies elsewhere.
     *
     * A step runs on a thread of its own, which Box3D's workers help. The same scene comes out the same
     * way whatever their number, on every platform.
     * https://box2d.org/documentation3d/
     */
    class Box3DPhysicsWorld final : public IPhysicsWorld {
    public:
        /** What Box3D does not keep for a body, or keeps per shape. */
        struct Body {
            b3BodyId mId{};
            ShapeHandle mShape{};
            eastl::vector<b3ShapeId> mShapes{};
            eastl::vector<b3BodyId> mFields{}; /**< bodies of height fields that start elsewhere */

            core::u64 mUserData{};
            core::u32 mLayer{};

            // Mass and surface.
            core::f32 mMass{ 1.0f };
            core::f32 mFriction{};
            core::f32 mRestitution{};

            bool mTrigger{};
            bool mIsSwept{};
        };

        Box3DPhysicsWorld( const PhysicsWorldDescription &description, PhysicsCapabilityFlags capabilities );

        Box3DPhysicsWorld( const Box3DPhysicsWorld & ) = delete;
        auto operator=( const Box3DPhysicsWorld & ) -> Box3DPhysicsWorld & = delete;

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

        auto SetIgnoredContactPairs( BodyPairs pairs ) -> bool override;

        auto ResetContacts() -> void override;
        auto RestartContactNotifications() -> void override;
        auto SetContactListeners( ContactListeners listeners ) -> void override;

        auto OverlapSphere( const core::double3 &center, core::f32 radius, const PhysicsQueryFilter &filter, eastl::vector<core::u64> &userData ) const -> void override;

        auto AddActorForce( PhysicsActorID actor, const core::float3 &force, PhysicsForceMode mode ) -> void override;
        auto AddActorTorque( PhysicsActorID actor, const core::float3 &torque, PhysicsForceMode mode ) -> void override;

        auto SetGravity( const core::float3 &gravity ) -> void override;

        auto FinishStep() -> void override;
        auto StartStep( core::f32 step ) -> void override;

        // For the world's features.

        /** Shapes that belong to no scene body need an owner too, before the next step. */
        auto AddOwner( b3ShapeId shape, const Box3DShapeOwner &owner ) -> void;

        /** The shape is about to be destroyed; it is still named by the events of the next step. */
        auto RetireOwner( b3ShapeId shape ) -> void;

        /** Moves a shape to another layer. */
        auto SetOwnerLayer( b3ShapeId shape, core::u32 layer ) -> void;

        MKT_NODISCARD auto GetContactBuffer() -> ContactEventBuffer &;

        /** The nearest thing a shape at @p origin hits on its way. A single point is a ray. */
        MKT_NODISCARD auto Cast( const core::double3 &origin, const b3ShapeProxy &shape, const core::float3 &way, const Box3DQueryFilter &filter ) const -> PhysicsRayHit;

        /** Whose shapes one at @p origin touches, each owner once. */
        MKT_NODISCARD auto FindOverlaps( const core::double3 &origin, const b3ShapeProxy &shape, const Box3DQueryFilter &filter ) const -> eastl::vector<core::u64>;

        /** Which shapes one on @p layer meets. */
        MKT_NODISCARD auto MakeFilter( core::u32 layer, Box3DShapeGroup group ) const -> b3Filter;

        /** Null for shapes that are gone. */
        MKT_NODISCARD auto FindOwner( b3ShapeId shape ) const -> const Box3DShapeOwner *;

        /** Every scene body by its actor id. */
        MKT_NODISCARD auto GetBodies() const -> const ankerl::unordered_dense::map<core::u64, Body> &;

        MKT_NODISCARD auto GetId() const -> b3WorldId;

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

        ~Box3DPhysicsWorld() override;

    protected:
        MKT_NODISCARD auto FindFeature( PhysicsCapabilityFlags capability ) -> PhysicsFeature * override;

    private:
        // [Internal usage]
        auto ReadEvents() -> void;
        auto CreateShapes( Body &body ) -> void;
        auto DestroyShapes( Body &body ) -> void;
        auto ApplyMass( const Body &body ) -> void;
        auto SetEnabled( const Body &body, bool enabled ) -> void;

        MKT_NODISCARD auto Find( PhysicsActorID actor ) -> Body *;
        MKT_NODISCARD auto Find( PhysicsActorID actor ) const -> const Body *;

    private:
        b3WorldId mWorld{};
        PhysicsCapabilityFlags mCapabilities{};

        // Bodies, and whose their shapes are.
        ankerl::unordered_dense::map<core::u64, Body> mBodies{};
        ankerl::unordered_dense::map<core::u64, Box3DShapeOwner> mOwners{};
        eastl::vector<core::u64> mRetiredOwners{};

        // One row per layer; the bridge sets the project's table before the first body.
        eastl::array<core::u32, 32> mLayerCollisions{};

        ContactEventBuffer mContacts{};

        // Parts of the simulation.
        eastl::unique_ptr<Box3DJointSimulation> mJoints{};
        eastl::unique_ptr<Box3DCharacterSimulation> mCharacters{};
        eastl::unique_ptr<Box3DRagdollSimulation> mRagdolls{};
        eastl::unique_ptr<Box3DDestruction> mDestruction{};
        eastl::unique_ptr<Box3DDebugDraw> mDebugDraw{};
        eastl::unique_ptr<Box3DRecording> mRecording{};

        // The step under way.
        std::future<void> mStep{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D

#endif// MIKOTO_PHYSICS_BOX3D_PHYSICS_WORLD_HH
