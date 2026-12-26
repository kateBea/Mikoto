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

#include <Physics/Box3D/Box3DRagdolls.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/numeric_limits.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Physics/Box3D/Box3DJoints.hh>
#include <Physics/Box3D/Box3DPhysicsWorld.hh>
#include <Physics/Box3D/Box3DUtility.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // Joints resist a little, so a fallen body settles instead of flapping; newton metres.
    static constexpr f32 kJointFriction{ 1.5f };
    static constexpr f32 kPartFriction{ 0.7f };
    static constexpr f32 kPartLinearDamping{ 0.1f };
    static constexpr f32 kPartAngularDamping{ 0.4f };

    // A jump in the animation, such as a teleport, doesn't become a throw.
    static constexpr f32 kFastestPart{ 25.0f };
    static constexpr f32 kFastestTurn{ 30.0f };

    static auto Clamp( const float3 &velocity, const f32 fastest ) -> float3 {
        const auto speed{ glm::length( velocity ) };
        return speed > fastest ? velocity * ( fastest / speed ) : velocity;
    }

    struct PartVelocity {
        float3 mLinear{};
        float3 mAngular{};
    };

    // What takes the part's center of mass and its turn from one pose to another.
    static auto GetVelocity( const PhysicsPose &from, const PhysicsPose &to, const float3 &center, const f32 seconds ) -> PartVelocity {
        if ( seconds <= 0.0f ) {
            return {};
        }

        const float3 way{ ( to.mPosition + double3{ to.mRotation * center } ) - ( from.mPosition + double3{ from.mRotation * center } ) };
        auto turn{ to.mRotation * glm::conjugate( from.mRotation ) };
        turn = turn.w < 0.0f ? -turn : turn;
        const auto angle{ glm::angle( turn ) };
        const auto axis{ angle > 0.0f ? glm::axis( turn ) : float3{} };
        return { .mLinear = Clamp( way / seconds, kFastestPart ), .mAngular = Clamp( axis * ( angle / seconds ), kFastestTurn ) };
    }

    // A joint's frame: X along the limb, Y the hinge it bends about.
    static auto MakeJointRotation( const float3 &along, const float3 &hinge ) -> quat {
        const auto x{ glm::normalize( along ) };
        const auto z{ glm::normalize( glm::cross( x, hinge ) ) };
        return glm::normalize( glm::quat_cast( float3x3{ x, glm::cross( z, x ), z } ) );
    }

    Box3DRagdollSimulation::Box3DRagdollSimulation( Box3DPhysicsWorld &world )
        : mWorld{ world } {
    }

    auto Box3DRagdollSimulation::Find( const PhysicsRagdollID ragdoll ) const -> const Ragdoll * {
        const auto found{ mRagdolls.find( ragdoll.mValue ) };
        return found == mRagdolls.end() ? nullptr : &found->second;
    }

    auto Box3DRagdollSimulation::CreateRagdoll( const PhysicsRagdollDescription &description ) -> PhysicsRagdollID {
        MKT_BEGIN_PROFILER();
        Ragdoll ragdoll{};
        ragdoll.reserve( description.mParts.size() );

        for ( const auto &source: description.mParts ) {
            const auto rotation{ glm::normalize( source.mRest.mRotation ) };

            auto body{ b3DefaultBodyDef() };
            body.type = b3_dynamicBody;
            body.position = ToBox3D( source.mRest.mPosition );
            body.rotation = ToBox3D( rotation );
            body.linearDamping = kPartLinearDamping;
            body.angularDamping = kPartAngularDamping;
            // It lies still until it is placed.
            body.isAwake = false;

            auto shape{ b3DefaultShapeDef() };
            shape.baseMaterial.friction = kPartFriction;
            shape.filter = mWorld.MakeFilter( description.mLayer, Box3DShapeGroup::eRagdoll );
            shape.enableSensorEvents = true;
            shape.enableContactEvents = true;

            Part part{ .mBody = b3CreateBody( mWorld.GetId(), &body ) };

            if ( glm::length( source.mEnd - source.mStart ) > B3_MIN_CAPSULE_LENGTH ) {
                const b3Capsule capsule{
                    .center1 = ToBox3D( source.mStart ),
                    .center2 = ToBox3D( source.mEnd ),
                    .radius = source.mRadius,
                };
                part.mShape = b3CreateCapsuleShape( part.mBody, &shape, &capsule );
            }
            else {
                const b3Sphere sphere{
                    .center = ToBox3D( ( source.mStart + source.mEnd ) * 0.5f ),
                    .radius = source.mRadius,
                };
                part.mShape = b3CreateSphereShape( part.mBody, &shape, &sphere );
            }

            SetBox3DMass( part.mBody, source.mMass );
            mWorld.AddOwner( part.mShape, {
                .mActor = GetActorOf( part.mBody ),
                .mUserData = description.mUserData,
                .mLayer = description.mLayer,
                .mGroup = Box3DShapeGroup::eRagdoll,
            } );
            ragdoll.push_back( part );

            if ( source.mParent < 0 ) {
                continue;
            }

            const auto &parent{ description.mParts[static_cast<usize>( source.mParent )] };
            const auto toParent{ glm::conjugate( glm::normalize( parent.mRest.mRotation ) ) };

            auto base{ b3DefaultWeldJointDef().base };
            base.bodyIdA = ragdoll[static_cast<usize>( source.mParent )].mBody;
            base.bodyIdB = part.mBody;
            base.localFrameA = {
                .p = ToBox3D( toParent * float3{ source.mRest.mPosition - parent.mRest.mPosition } ),
                .q = ToBox3D( toParent * MakeJointRotation( source.mMiddle, source.mHinge ) ),
            };
            base.localFrameB = {
                .p = {},
                .q = ToBox3D( glm::conjugate( rotation ) * MakeJointRotation( source.mAlong, source.mHinge ) ),
            };
            base.collideConnected = false;

            static_cast<void>( CreateBox3DSwingJoint( mWorld.GetId(), base, {
                .mSwing = source.mSwing,
                .mSide = source.mSide,
                .mMinTwist = -source.mTwist,
                .mMaxTwist = source.mTwist,
                .mFriction = kJointFriction,
            } ) );
        }

        const PhysicsRagdollID id{ mNextID++ };
        mRagdolls.emplace( id.mValue, eastl::move( ragdoll ) );
        return id;
    }

    auto Box3DRagdollSimulation::DestroyRagdoll( const PhysicsRagdollID ragdoll ) -> void {
        if ( const auto *parts{ Find( ragdoll ) } ) {
            for ( const auto &part: *parts ) {
                mWorld.RetireOwner( part.mShape );
                b3DestroyBody( part.mBody );
            }

            mRagdolls.erase( ragdoll.mValue );
        }
    }

    auto Box3DRagdollSimulation::PlaceRagdoll( const PhysicsRagdollID ragdoll, const eastl::span<const PhysicsPose> poses, const eastl::span<const PhysicsPose> previous, const f32 seconds ) -> void {
        const auto *parts{ Find( ragdoll ) };

        for ( usize index{}; parts && index < eastl::min( poses.size(), parts->size() ); ++index ) {
            const auto body{ ( *parts )[index].mBody };
            const auto velocity{ GetVelocity( previous[index], poses[index], ToFloat3( b3Body_GetLocalCenterOfMass( body ) ), seconds ) };
            b3Body_SetTransform( body, ToBox3D( poses[index].mPosition ), ToBox3D( glm::normalize( poses[index].mRotation ) ) );
            b3Body_SetAwake( body, true );
            b3Body_SetLinearVelocity( body, ToBox3D( velocity.mLinear ) );
            b3Body_SetAngularVelocity( body, ToBox3D( velocity.mAngular ) );
        }
    }

    auto Box3DRagdollSimulation::DriveRagdoll( const PhysicsRagdollID ragdoll, const eastl::span<const PhysicsPose> targets, const eastl::span<const f32> shares, const f32 step ) -> void {
        const auto *parts{ Find( ragdoll ) };

        for ( usize index{}; parts && index < eastl::min( targets.size(), parts->size() ); ++index ) {
            if ( shares[index] <= 0.0f ) {
                continue;
            }

            const auto body{ ( *parts )[index].mBody };
            const auto now{ ToPose( b3Body_GetTransform( body ) ) };
            const auto wanted{ GetVelocity( now, targets[index], ToFloat3( b3Body_GetLocalCenterOfMass( body ) ), step ) };
            b3Body_SetAwake( body, true );
            b3Body_SetLinearVelocity( body, ToBox3D( glm::mix( ToFloat3( b3Body_GetLinearVelocity( body ) ), wanted.mLinear, shares[index] ) ) );
            b3Body_SetAngularVelocity( body, ToBox3D( glm::mix( ToFloat3( b3Body_GetAngularVelocity( body ) ), wanted.mAngular, shares[index] ) ) );
        }
    }

    auto Box3DRagdollSimulation::PushRagdoll( const PhysicsRagdollID ragdoll, const double3 &point, const float3 &impulse ) -> void {
        const auto *parts{ Find( ragdoll ) };
        b3BodyId nearest{};
        auto shortest{ eastl::numeric_limits<f64>::max() };

        for ( usize index{}; parts && index < parts->size(); ++index ) {
            const auto body{ ( *parts )[index].mBody };
            const auto distance{ glm::distance( ToDouble3( b3Body_GetWorldCenterOfMass( body ) ), point ) };

            if ( distance < shortest ) {
                shortest = distance;
                nearest = body;
            }
        }

        if ( b3Body_IsValid( nearest ) ) {
            b3Body_ApplyLinearImpulse( nearest, ToBox3D( impulse ), ToBox3D( point ), true );
        }
    }

    auto Box3DRagdollSimulation::ReadRagdoll( const PhysicsRagdollID ragdoll, const eastl::span<PhysicsPose> poses ) const -> bool {
        const auto *parts{ Find( ragdoll ) };
        bool isMoving{};

        for ( usize index{}; parts && index < eastl::min( poses.size(), parts->size() ); ++index ) {
            const auto body{ ( *parts )[index].mBody };
            poses[index] = ToPose( b3Body_GetTransform( body ) );
            isMoving = isMoving || b3Body_IsAwake( body );
        }

        return isMoving;
    }
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D
