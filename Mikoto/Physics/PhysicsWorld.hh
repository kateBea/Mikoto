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

#ifndef MIKOTO_PHYSICS_PHYSICS_WORLD_HH
#define MIKOTO_PHYSICS_PHYSICS_WORLD_HH

#include <EASTL/set.h>
#include <EASTL/span.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/ContactEvents.hh>
#include <Physics/PhysicsCapabilities.hh>
#include <Physics/PhysicsTypes.hh>

namespace mikoto::physics {

    /** Base of the optional parts of a world ( soft bodies, vehicles, … ). Each feature names the
     * capability it implements in kCapability and is reached through IPhysicsWorld::GetFeature.
     */
    class PhysicsFeature {
    public:
        virtual ~PhysicsFeature() = default;
    };

    /** Pairs of actors by user data, the smaller number first. */
    using BodyPairs = eastl::set<eastl::pair<core::u64, core::u64>>;

    /** One scene's simulation, created by an engine. It knows actors, joints and queries by
     * handle, never the scene: PhysicsSceneBridge keeps the two in step. Positions are absolute,
     * in double precision.
     *
     * The interface follows Jolt's BodyInterface ( https://jrouwe.github.io/JoltPhysics/ ).
     * Unless a call says otherwise, it runs on the world's thread and never while a step runs
     * ( between StartStep and FinishStep ).
     */
    class IPhysicsWorld {
    public:
        // Actors, in batches ( Jolt: CreateBody, AddBodiesPrepare / Finalize / Abort ). Jolt
        // advises always adding in batches; adding one at a time degrades the broadphase.

        /** Creates actors outside the simulation. Any thread. A failed creation ( capacity )
         * leaves its handle invalid.
         */
        virtual auto CreateActors( eastl::span<const PhysicsActorDescription> descriptions, eastl::span<PhysicsActorID> actors ) -> void = 0;

        /** Inserts a prepared batch atomically. World thread, between steps. */
        virtual auto CommitActors( PhysicsActorBatch &batch, PhysicsActivation activation ) -> void = 0;

        /** Gives a prepared batch up ( streaming: the player turned back ). Any thread. */
        virtual auto AbortActors( PhysicsActorBatch &batch ) -> void = 0;

        /** Takes actors out of the simulation, in one batch. */
        virtual auto RemoveActors( eastl::span<const PhysicsActorID> actors ) -> void = 0;

        /** Destroys actors that are not, or no longer, in the simulation. Any thread. */
        virtual auto DestroyActors( eastl::span<const PhysicsActorID> actors ) -> void = 0;

        /** @param updateMass Recomputes mass and inertia from the new shape. */
        virtual auto SetActorShape( PhysicsActorID actor, const ShapeHandle &shape, bool updateMass, PhysicsActivation activation ) -> void = 0;

        /** Takes the heights of @p field from sample @p first to @p end, excluded, into the actor's shape,
         * which was cooked from the same field before they changed. Bodies on it wake up.
         * @return False when the shape can't hold them: cook the field again. */
        virtual auto SetActorHeights( PhysicsActorID actor, const ColliderShapeDescription &field, core::uint2 first, core::uint2 end ) -> bool = 0;

        virtual auto SetActorPose( PhysicsActorID actor, const PhysicsPose &pose, PhysicsActivation activation ) -> void = 0;

        /** Moves a kinematic actor to @p pose over the next step of @p step seconds as a velocity,
         * so bodies and characters resting on it are carried along.
         */
        virtual auto MoveActorKinematic( PhysicsActorID actor, const PhysicsPose &pose, core::f32 step ) -> void = 0;

        virtual auto SetActorTrigger( PhysicsActorID actor, bool trigger ) -> void = 0;
        virtual auto SetActorGravityFactor( PhysicsActorID actor, core::f32 factor ) -> void = 0;
        virtual auto SetActorLinearVelocity( PhysicsActorID actor, const core::float3 &velocity ) -> void = 0;
        virtual auto SetActorAngularVelocity( PhysicsActorID actor, const core::float3 &velocity ) -> void = 0;
        virtual auto SetActorMotion( PhysicsActorID actor, PhysicsMotionType motion, PhysicsActivation activation ) -> void = 0;
        virtual auto SetActorVelocity( PhysicsActorID actor, const core::float3 &linear, const core::float3 &angular ) -> void = 0;

        /** Moves a body to another layer; what it touches is looked at again in the next step. */
        virtual auto SetActorLayer( PhysicsActorID actor, core::u32 layer ) -> void = 0;

        /** One row per layer: a bit for each layer its bodies collide with. */
        virtual auto SetLayerCollisions( eastl::span<const core::u32> collisions ) -> void = 0;

        /** Keeps a body from turning. */
        virtual auto SetActorFreezeRotation( PhysicsActorID actor, bool frozen ) -> void = 0;

        /** Scales the shape's mass properties to @p mass ( dynamic actors ). */
        virtual auto SetActorMass( PhysicsActorID actor, core::f32 mass ) -> void = 0;
        virtual auto SetActorMaterial( PhysicsActorID actor, core::f32 friction, core::f32 restitution ) -> void = 0;
        virtual auto ActivateActor( PhysicsActorID actor ) -> void = 0;

        /** Actor pairs ( by user data ) that never collide, such as bodies a joint connects.
         * @return Whether the set changed.
         */
        virtual auto SetIgnoredContactPairs( BodyPairs pairs ) -> bool = 0;

        /** Only contacts of these actors, by user data, become events. Nobody's do at first. */
        virtual auto SetContactListeners( ContactListeners listeners ) -> void = 0;

        virtual auto RestartContactNotifications() -> void = 0;

        /** Forgets every contact and reported solver error; after clearing the actors. */
        virtual auto ResetContacts() -> void = 0;

        /** The user data ( actor ids ) of every body a sphere touches, each once. */
        virtual auto OverlapSphere( const core::double3 &center, core::f32 radius, const PhysicsQueryFilter &filter, eastl::vector<core::u64> &userData ) const -> void = 0;

        /** Forces at the centre of mass, and torques; they wake the body. */
        virtual auto AddActorForce( PhysicsActorID actor, const core::float3 &force, PhysicsForceMode mode ) -> void = 0;
        virtual auto AddActorTorque( PhysicsActorID actor, const core::float3 &torque, PhysicsForceMode mode ) -> void = 0;

        virtual auto SetGravity( const core::float3 &gravity ) -> void = 0;

        /** Starts one fixed step on the backend's jobs and returns. Nothing may read or write
         * actors until FinishStep; Jolt locks every body for the step's duration.
         */
        virtual auto StartStep( core::f32 step ) -> void = 0;

        /** Waits for the step and reads it back. Does nothing when no step runs. */
        virtual auto FinishStep() -> void = 0;

        auto Step( const core::f32 step ) -> void {
            StartStep( step );
            FinishStep();
        }

        /** The capabilities this world enabled: the engine's, filtered by the description. */
        MKT_NODISCARD virtual auto GetCapabilities() const -> PhysicsCapabilityFlags = 0;

        /** Prepares created actors for one insert. Any thread, without affecting the simulation. */
        MKT_NODISCARD virtual auto PrepareActors( eastl::span<const PhysicsActorID> actors ) -> PhysicsActorBatch = 0;

        MKT_NODISCARD virtual auto GetActorCount() const -> core::usize = 0;
        MKT_NODISCARD virtual auto GetActorBounds( PhysicsActorID actor ) const -> PhysicsBounds = 0;
        MKT_NODISCARD virtual auto ReadActor( PhysicsActorID actor, PhysicsActorState &state ) const -> bool = 0;

        /** Contacts gathered by the steps, by user data ( the scene actors' GUIDs ). */
        MKT_NODISCARD virtual auto GetContactEvents() -> eastl::vector<ContactEvent> = 0;
        MKT_NODISCARD virtual auto GetDroppedContactEventCount() const -> core::usize = 0;

        /** Any thread, outside a step. */
        MKT_NODISCARD virtual auto CastRay( const PhysicsRay &ray, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit = 0;

        /** Sweeps a sphere of @p radius along the ray ( its direction's length is the distance ). */
        MKT_NODISCARD virtual auto CastSphere( const PhysicsRay &ray, core::f32 radius, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit = 0;

        MKT_NODISCARD virtual auto GetGravity() const -> core::float3 = 0;

        MKT_NODISCARD virtual auto IsStepping() const -> bool = 0;

        /** The world's implementation of @p Feature, or null when it lacks the capability. */
        template<typename Feature>
        MKT_NODISCARD auto GetFeature() -> Feature * {
            return static_cast<Feature *>( FindFeature( Feature::kCapability ) );
        }

        template<typename Feature>
        MKT_NODISCARD auto GetFeature() const -> const Feature * {
            return static_cast<const Feature *>( const_cast<IPhysicsWorld *>( this )->FindFeature( Feature::kCapability ) );
        }

        virtual ~IPhysicsWorld() = default;

    protected:
        MKT_NODISCARD virtual auto FindFeature( PhysicsCapabilityFlags capability ) -> PhysicsFeature * = 0;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_WORLD_HH
