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

#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>

#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

namespace mikoto::physics::jolt {

    using namespace mikoto::core;

    // Joints resist a little, so a fallen body settles instead of flapping; newton meters.
    static constexpr f32 kJointFriction{ 1.5f };
    static constexpr f32 kPartFriction{ 0.7f };
    static constexpr f32 kPartLinearDamping{ 0.1f };
    static constexpr f32 kPartAngularDamping{ 0.4f };

    // A jump in the animation, such as a teleport, doesn't become a throw.
    static constexpr f32 kFastestPart{ 25.0f };
    static constexpr f32 kFastestTurn{ 30.0f };

    // Below this length a capsule is a ball.
    static constexpr f32 kShortestCapsule{ 1e-3f };

    static auto CreatePartShape( const PhysicsRagdollPart &part ) -> JPH::ShapeRefC {
        const auto start{ ToJolt( part.mStart ) };
        const auto along{ ToJolt( part.mEnd ) - start };
        const auto length{ along.Length() };
        const auto middle{ start + along * 0.5f };

        if ( length < kShortestCapsule ) {
            return new JPH::RotatedTranslatedShape{ middle, JPH::Quat::sIdentity(), new JPH::SphereShape{ part.mRadius } };
        }

        const auto rotation{ JPH::Quat::sFromTo( JPH::Vec3::sAxisY(), along / length ) };
        return new JPH::RotatedTranslatedShape{ middle, rotation, new JPH::CapsuleShape{ length * 0.5f, part.mRadius } };
    }

    static auto Clamp( JPH::Vec3Arg velocity, const f32 fastest ) -> JPH::Vec3 {
        const auto speed{ velocity.Length() };
        return speed > fastest ? velocity * ( fastest / speed ) : velocity;
    }

    struct PartVelocity {
        JPH::Vec3 mLinear{ JPH::Vec3::sZero() };
        JPH::Vec3 mAngular{ JPH::Vec3::sZero() };
    };

    // What takes the part's center of mass and its turn from one pose to another.
    static auto GetVelocity( const PhysicsPose &from, const PhysicsPose &to, JPH::Vec3Arg center, const f32 seconds ) -> PartVelocity {
        if ( seconds <= 0.0f ) {
            return {};
        }

        const auto first{ ToJolt( from.mRotation ) };
        const auto second{ ToJolt( to.mRotation ) };
        const JPH::Vec3 way{ ( ToJolt( to.mPosition ) + second * center ) - ( ToJolt( from.mPosition ) + first * center ) };

        JPH::Vec3 axis{};
        f32 angle{};
        ( second * first.Conjugated() ).EnsureWPositive().GetAxisAngle( axis, angle );
        return { .mLinear = Clamp( way / seconds, kFastestPart ), .mAngular = Clamp( axis * ( angle / seconds ), kFastestTurn ) };
    }

    JoltRagdollSimulation::JoltRagdollSimulation( JoltPhysicsWorld &world )
        : mWorld{ world } {
    }

    JoltRagdollSimulation::~JoltRagdollSimulation() {
        for ( auto &[id, ragdoll]: mRagdolls ) {
            ragdoll->RemoveFromPhysicsSystem();
        }
    }

    auto JoltRagdollSimulation::FindRagdoll( const PhysicsRagdollID ragdoll ) const -> JPH::Ragdoll * {
        const auto found{ mRagdolls.find( ragdoll.mValue ) };
        return found == mRagdolls.end() ? nullptr : found->second.GetPtr();
    }

    auto JoltRagdollSimulation::CreateRagdoll( const PhysicsRagdollDescription &description ) -> PhysicsRagdollID {
        MKT_BEGIN_PROFILER();
        JPH::Ref<JPH::RagdollSettings> settings{ new JPH::RagdollSettings{} };
        settings->mSkeleton = new JPH::Skeleton{};
        settings->mParts.resize( description.mParts.size() );

        for ( usize index{}; index < description.mParts.size(); ++index ) {
            const auto &source{ description.mParts[index] };
            settings->mSkeleton->AddJoint( string::Format( "{}", index ).c_str(), source.mParent );

            auto &part{ settings->mParts[index] };
            part.SetShape( CreatePartShape( source ) );
            part.mPosition = ToJolt( source.mRest.mPosition );
            part.mRotation = ToJolt( source.mRest.mRotation );
            part.mMotionType = JPH::EMotionType::Dynamic;
            part.mObjectLayer = ToObjectLayer( CollisionLayer::eRagdoll, description.mLayer );
            part.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            part.mMassPropertiesOverride.mMass = source.mMass;
            part.mFriction = kPartFriction;
            part.mLinearDamping = kPartLinearDamping;
            part.mAngularDamping = kPartAngularDamping;

            if ( source.mParent < 0 ) {
                continue;
            }

            JPH::Ref<JPH::SwingTwistConstraintSettings> joint{ new JPH::SwingTwistConstraintSettings{} };
            joint->mPosition1 = part.mPosition;
            joint->mPosition2 = part.mPosition;
            joint->mTwistAxis1 = ToJolt( source.mMiddle );
            joint->mTwistAxis2 = ToJolt( source.mAlong );
            joint->mPlaneAxis1 = ToJolt( source.mHinge );
            joint->mPlaneAxis2 = ToJolt( source.mHinge );
            joint->mSwingType = JPH::ESwingType::Pyramid;
            // Jolt names these after the axes they keep near, not the ones it turns about.
            joint->mNormalHalfConeAngle = source.mSwing;
            joint->mPlaneHalfConeAngle = source.mSide;
            joint->mTwistMinAngle = -source.mTwist;
            joint->mTwistMaxAngle = source.mTwist;
            joint->mMaxFrictionTorque = kJointFriction;
            part.mToParent = joint;
        }

        // Light parts under heavy ones shake; this evens their weights out.
        ( void )settings->Stabilize();
        settings->DisableParentChildCollisions();
        settings->CalculateBodyIndexToConstraintIndex();

        JPH::Ref<JPH::Ragdoll> ragdoll{ settings->CreateRagdoll( static_cast<JPH::CollisionGroup::GroupID>( ++mNextID ), description.mUserData, &mWorld.GetSystem() ) };

        if ( !ragdoll ) {
            return {};
        }

        ragdoll->AddToPhysicsSystem( JPH::EActivation::DontActivate );
        const PhysicsRagdollID id{ mNextID };
        mRagdolls.emplace( id.mValue, ragdoll );
        return id;
    }

    auto JoltRagdollSimulation::DestroyRagdoll( const PhysicsRagdollID ragdoll ) -> void {
        if ( auto *found{ FindRagdoll( ragdoll ) } ) {
            found->RemoveFromPhysicsSystem();
            mRagdolls.erase( ragdoll.mValue );
        }
    }

    auto JoltRagdollSimulation::PlaceRagdoll( const PhysicsRagdollID ragdoll, const eastl::span<const PhysicsPose> poses, const eastl::span<const PhysicsPose> previous,
        const f32 seconds ) -> void {
        const auto *found{ FindRagdoll( ragdoll ) };

        if ( !found ) {
            return;
        }

        auto &bodies{ mWorld.GetBodyInterface() };

        for ( usize index{}; index < poses.size(); ++index ) {
            const auto id{ found->GetBodyID( static_cast<i32>( index ) ) };
            const auto &body{ *mWorld.GetBody( JoltPhysicsWorld::ToActorID( id ) ) };
            const auto velocity{ GetVelocity( previous[index], poses[index], body.GetShape()->GetCenterOfMass(), seconds ) };
            bodies.SetPositionRotationAndVelocity( id, ToJolt( poses[index].mPosition ), ToJolt( poses[index].mRotation ), velocity.mLinear, velocity.mAngular );
            bodies.ActivateBody( id );
        }
    }

    auto JoltRagdollSimulation::DriveRagdoll( const PhysicsRagdollID ragdoll, const eastl::span<const PhysicsPose> targets, const eastl::span<const f32> shares, const f32 step ) -> void {
        const auto *found{ FindRagdoll( ragdoll ) };

        if ( !found ) {
            return;
        }

        auto &bodies{ mWorld.GetBodyInterface() };

        for ( usize index{}; index < targets.size(); ++index ) {
            if ( shares[index] <= 0.0f ) {
                continue;
            }

            const auto id{ found->GetBodyID( static_cast<i32>( index ) ) };
            const auto &body{ *mWorld.GetBody( JoltPhysicsWorld::ToActorID( id ) ) };
            const auto now{ ToPose( body.GetPosition(), body.GetRotation() ) };
            const auto wanted{ GetVelocity( now, targets[index], body.GetShape()->GetCenterOfMass(), step ) };

            const auto linear{ body.GetLinearVelocity() + ( wanted.mLinear - body.GetLinearVelocity() ) * shares[index] };
            const auto angular{ body.GetAngularVelocity() + ( wanted.mAngular - body.GetAngularVelocity() ) * shares[index] };
            bodies.SetLinearAndAngularVelocity( id, linear, angular );
        }
    }

    auto JoltRagdollSimulation::PushRagdoll( const PhysicsRagdollID ragdoll, const double3 &point, const float3 &impulse ) -> void {
        const auto *found{ FindRagdoll( ragdoll ) };

        if ( !found ) {
            return;
        }

        const auto place{ ToJolt( point ) };
        JPH::BodyID nearest{};
        f32 shortest{ FLT_MAX };

        for ( const auto &id: found->GetBodyIDs() ) {
            const auto &body{ *mWorld.GetBody( JoltPhysicsWorld::ToActorID( id ) ) };
            const auto distance{ JPH::Vec3{ body.GetCenterOfMassPosition() - place }.LengthSq() };

            if ( distance < shortest ) {
                shortest = distance;
                nearest = id;
            }
        }

        mWorld.GetBodyInterface().AddImpulse( nearest, ToJolt( impulse ), place );
    }

    auto JoltRagdollSimulation::ReadRagdoll( const PhysicsRagdollID ragdoll, const eastl::span<PhysicsPose> poses ) const -> bool {
        const auto *found{ FindRagdoll( ragdoll ) };

        if ( !found ) {
            return false;
        }

        auto moving{ false };

        for ( usize index{}; index < poses.size(); ++index ) {
            const auto &body{ *mWorld.GetBody( JoltPhysicsWorld::ToActorID( found->GetBodyID( static_cast<i32>( index ) ) ) ) };
            poses[index] = ToPose( body.GetPosition(), body.GetRotation() );
            moving |= body.IsActive();
        }

        return moving;
    }
}// namespace mikoto::physics::jolt
