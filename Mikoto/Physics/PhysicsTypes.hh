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

#ifndef MIKOTO_PHYSICS_PHYSICS_TYPES_HH
#define MIKOTO_PHYSICS_PHYSICS_TYPES_HH

#include <EASTL/shared_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/Shape.hh>

namespace mikoto::physics {

    /** An opaque per-world handle. The backend packs its own identity into it ( Jolt: a body's
     * index and sequence number ), so a stale handle is detected instead of reused.
     */
    template<typename Tag>
    struct PhysicsHandle {
        static constexpr core::u64 kInvalid{ ~core::u64{} };

        core::u64 mValue{ kInvalid };

        MKT_NODISCARD constexpr auto IsValid() const -> bool {
            return mValue != kInvalid;
        }

        MKT_NODISCARD constexpr auto operator==( const PhysicsHandle & ) const -> bool = default;
    };

    using PhysicsActorID = PhysicsHandle<struct PhysicsActorTag>;          // Jolt: Body
    using PhysicsJointID = PhysicsHandle<struct PhysicsJointTag>;          // Jolt: TwoBodyConstraint
    using PhysicsChainID = PhysicsHandle<struct PhysicsChainTag>;          // linked segments ( bridges )
    using PhysicsCharacterID = PhysicsHandle<struct PhysicsCharacterTag>;  // Jolt: Character / CharacterVirtual
    using PhysicsRagdollID = PhysicsHandle<struct PhysicsRagdollTag>;      // Jolt: Ragdoll
    using PhysicsVehicleID = PhysicsHandle<struct PhysicsVehicleTag>;      // Jolt: VehicleConstraint or six-DOF wheels

    /** Whether a body stays, is moved by code, or moves by forces. */
    enum class PhysicsMotionType : core::u8 {
        eStatic,
        eKinematic,
        eDynamic
    };

    /** Whether a changed body wakes up. */
    enum class PhysicsActivation : core::u8 {
        eActivate,
        eLeaveAsleep
    };

    /** An absolute world pose. Backends work in absolute double positions; the scene's float
     * matrices are relative to the world's origin, and the bridge converts.
     */
    struct PhysicsPose {
        core::double3 mPosition{};
        core::quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };

        MKT_NODISCARD auto operator==( const PhysicsPose & ) const -> bool = default;
    };

    /** An absolute position with a basis that need not be a pure rotation. */
    struct PhysicsTransform {
        core::double3 mPosition{};
        core::float3x3 mBasis{ 1.0f };
    };

    /** What an actor is created from ( Jolt: BodyCreationSettings ). */
    struct PhysicsActorDescription {
        ShapeHandle mShape{};
        PhysicsPose mPose{};

        core::float3 mLinearVelocity{};
        core::float3 mAngularVelocity{};

        PhysicsMotionType mMotion{ PhysicsMotionType::eStatic };

        // Mass and surface.
        core::f32 mMass{ 1.0f };
        core::f32 mFriction{ 1.0f };
        core::f32 mRestitution{ 0.0f };
        core::f32 mGravityFactor{ 1.0f };

        /** The scene actor's GUID: contacts, queries and debug drawing report it. */
        core::u64 mUserData{};
        core::u32 mLayer{}; /**< SetLayerCollisions says which layers meet */
        bool mTrigger{};
        bool mFreezeRotation{};
        bool mIsSwept{ true }; /**< can't pass through thin things between two steps; costs more */
    };

    /** An actor as the solver left it. The pose is the entity's origin, never the centre of mass. */
    struct PhysicsActorState {
        PhysicsPose mPose{};
        core::float3 mLinearVelocity{};
        core::float3 mAngularVelocity{};

        PhysicsMotionType mMotion{ PhysicsMotionType::eStatic };
        core::f32 mGravityFactor{ 1.0f };

        core::f32 mInverseMass{};
        core::f32 mFriction{};
        core::f32 mRestitution{};
        core::u32 mLayer{};

        // Flags.
        bool mActive{};
        bool mTrigger{};
        bool mFreezeRotation{};
        bool mInSimulation{};
        bool mMustBeStatic{};
    };

    /** An axis-aligned box in the world. */
    struct PhysicsBounds {
        core::double3 mCenter{};
        core::float3 mExtent{};
    };

    /** A ray in absolute world space; the direction's length is the ray's length. */
    struct PhysicsRay {
        core::double3 mOrigin{};
        core::float3 mDirection{};
    };

    /** How a force applies ( Unity's ForceMode ): Force and Acceleration act over the next
     * step, Impulse and VelocityChange at once; Acceleration and VelocityChange ignore mass.
     */
    enum class PhysicsForceMode : core::u8 {
        eForce,
        eAcceleration,
        eImpulse,
        eVelocityChange
    };

    /** Which bodies a query sees. Triggers are never hit. mAccept, when set, is asked about every
     * other candidate by its user data ( the scene's actor id ), so the scene can filter by what
     * physics does not know, such as actor layers.
     */
    struct PhysicsQueryFilter {
        using AcceptFunction = auto ( * )( const void *context, core::u64 userData ) -> bool;

        bool mStaticOnly{};
        AcceptFunction mAccept{};
        const void *mAcceptContext{};

        MKT_NODISCARD auto Accepts( const core::u64 userData ) const -> bool {
            return mAccept == nullptr || mAccept( mAcceptContext, userData );
        }
    };

    /** The first thing a ray hit. */
    struct PhysicsRayHit {
        PhysicsActorID mActor{};
        core::u64 mUserData{};
        core::double3 mPosition{};
        core::float3 mNormal{};
        core::f32 mFraction{ 1.0f };
        bool mHit{};
    };

    /** Backend state of a prepared batch ( Jolt: the BodyID array and its AddState ). */
    class PhysicsActorBatchState {
    public:
        virtual ~PhysicsActorBatchState() = default;
    };

    /** Actors prepared for one atomic insert. Prepared on any thread, committed or aborted once. */
    struct PhysicsActorBatch {
        eastl::shared_ptr<PhysicsActorBatchState> mState{};
        core::usize mCount{};

        MKT_NODISCARD auto IsEmpty() const -> bool {
            return mCount == 0;
        }
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_TYPES_HH
