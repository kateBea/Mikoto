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


#ifndef MIKOTO_PHYSICS_BOX2D_PHYSICS_WORLD_HH
#define MIKOTO_PHYSICS_BOX2D_PHYSICS_WORLD_HH

#if defined( MIKOTO_ENABLE_BOX2D )

#include <set>
#include <utility>

#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <box2d/box2d.h>

#include <Physics/PhysicsWorld.hh>
#include <Physics/PhysicsWorldDescription.hh>

namespace mikoto::physics {

    class Box2DDebugDraw;
    class Box2DJointSimulation;

    /** A 2D scene's simulation on Box2D. The interface's 3D values map to the XY
     * plane: positions and velocities keep X and Y, rotations turn about Z, and each body keeps
     * the Z it was placed at. Box2D has no batch insert, so a prepared batch is a list of bodies
     * created disabled and enabled on commit.
     * https://box2d.org/documentation/
     */
    class Box2DPhysicsWorld final : public IPhysicsWorld {
    public:
        /** What Box2D does not keep for a body, or keeps per shape. */
        struct Body {
            // The Box2D body and its shapes.
            b2BodyId mId{};
            ShapeHandle mShape{};
            eastl::vector<b2ShapeId> mShapes{};

            core::u64 mUserData{};
            core::u32 mLayer{};

            core::f64 mDepth{};

            // Mass and surface.
            core::f32 mMass{ 1.0f };
            core::f32 mFriction{};
            core::f32 mRestitution{};

            bool mTrigger{};
        };

        Box2DPhysicsWorld( const PhysicsWorldDescription &description, PhysicsCapabilityFlags capabilities );

        Box2DPhysicsWorld( const Box2DPhysicsWorld & ) = delete;

        auto operator=( const Box2DPhysicsWorld & ) -> Box2DPhysicsWorld & = delete;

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

        auto SetIgnoredContactPairs( std::set<std::pair<core::u64, core::u64>> pairs ) -> bool override;

        auto ResetContacts() -> void override;
        auto RestartContactNotifications() -> void override;

        auto OverlapSphere( const core::double3 &center, core::f32 radius, const PhysicsQueryFilter &filter, eastl::vector<core::u64> &userData ) const -> void override;

        auto AddActorForce( PhysicsActorID actor, const core::float3 &force, PhysicsForceMode mode ) -> void override;
        auto AddActorTorque( PhysicsActorID actor, const core::float3 &torque, PhysicsForceMode mode ) -> void override;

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

        /** The scene actor's GUID of a shape, also after Box2D destroyed it ( end events ); queries
         * hand it to their filter. */
        MKT_NODISCARD auto GetShapeUserData( b2ShapeId shape ) const -> core::u64;

        /** Every scene body by its actor id, for the debug view. */
        MKT_NODISCARD auto GetBodies() const -> const ankerl::unordered_dense::map<core::u64, Body> &;

        ~Box2DPhysicsWorld() override;

    protected:
        MKT_NODISCARD auto FindFeature( PhysicsCapabilityFlags capability ) -> PhysicsFeature * override;

    private:
        // [Internal usage]
        auto ReadEvents() -> void;
        auto ApplyMass( Body &body ) -> void;
        auto CreateShapes( Body &body ) -> void;
        auto ApplyFilter( const Body &body ) -> void;
        MKT_NODISCARD auto MakeFilter( core::u32 layer ) const -> b2Filter;
        auto DestroyShapes( Body &body ) -> void;

        MKT_NODISCARD auto Find( PhysicsActorID actor ) -> Body *;
        MKT_NODISCARD auto Find( PhysicsActorID actor ) const -> const Body *;

        static auto ShouldCollide( b2ShapeId shapeA, b2ShapeId shapeB, void *context ) -> bool;

    private:
        b2WorldId mWorld{};
        PhysicsCapabilityFlags mCapabilities{};

        // Bodies, and the actors their shapes belong to.
        ankerl::unordered_dense::map<core::u64, Body> mBodies{};

        // One row per layer; the bridge sets the project's table before the first body.
        eastl::array<core::u32, 32> mLayerCollisions{};
        ankerl::unordered_dense::map<core::u64, core::u64> mShapeUserData{};

        // Shape handles to reuse.
        eastl::vector<core::u64> mRetiredShapes{};

        std::set<std::pair<core::u64, core::u64>> mIgnoredPairs{};

        ContactEventBuffer mContacts{};

        // Parts of the simulation.
        eastl::unique_ptr<Box2DJointSimulation> mJoints{};
        eastl::unique_ptr<Box2DDebugDraw> mDebugDraw{};

        bool mStepping{};
    };

}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX2D

#endif// MIKOTO_PHYSICS_BOX2D_PHYSICS_WORLD_HH
