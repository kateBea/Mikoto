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

#include <Physics/Box3D/Box3DDestruction.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Physics/Box3D/Box3DPhysicsWorld.hh>
#include <Physics/Box3D/Box3DShape.hh>
#include <Physics/Box3D/Box3DUtility.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // Box3D adds up what it pushes with in two passes of every sub-step, so its sum is twice the push.
    static constexpr f32 kImpulseShare{ 0.5f };

    static auto IsMoving( const b3BodyId body ) -> bool {
        return b3Body_GetType( body ) != b3_staticBody && b3Body_IsAwake( body );
    }

    Box3DDestruction::Box3DDestruction( Box3DPhysicsWorld &world )
        : mWorld{ world } {
    }

    auto Box3DDestruction::Watch( const PhysicsActorID actor ) -> void {
        mWatched.insert( actor.mValue );
    }

    auto Box3DDestruction::Unwatch( const PhysicsActorID actor ) -> void {
        mWatched.erase( actor.mValue );
    }

    auto Box3DDestruction::StartStep() -> void {
        mSpeeds.clear();

        if ( mWatched.empty() ) {
            return;
        }

        for ( const auto &[id, body]: mWorld.GetBodies() ) {
            if ( b3Body_IsEnabled( body.mId ) && IsMoving( body.mId ) ) {
                mSpeeds.emplace( id, Speed{
                    .mLinear = ToFloat3( b3Body_GetLinearVelocity( body.mId ) ),
                    .mAngular = ToFloat3( b3Body_GetAngularVelocity( body.mId ) ),
                } );
            }
        }
    }

    auto Box3DDestruction::FinishStep() -> void {
        MKT_BEGIN_PROFILER();
        eastl::vector<b3ContactData> contacts{};

        for ( const auto actor: mWatched ) {
            const auto body{ b3LoadBodyId( actor ) };

            if ( !b3Body_IsValid( body ) || !b3Body_IsEnabled( body ) ) {
                continue;
            }

            contacts.resize( static_cast<usize>( b3Body_GetContactCapacity( body ) ) );
            contacts.resize( static_cast<usize>( b3Body_GetContactData( body, contacts.data(), static_cast<int>( contacts.size() ) ) ) );

            for ( const auto &contact: contacts ) {
                ReadContact( body, contact );
            }
        }
    }

    auto Box3DDestruction::ReadContact( const b3BodyId watched, const b3ContactData &contact ) -> void {
        const auto a{ b3Shape_GetBody( contact.shapeIdA ) };
        const auto b{ b3Shape_GetBody( contact.shapeIdB ) };
        const bool isFirst{ B3_ID_EQUALS( watched, a ) };
        const auto other{ isFirst ? b : a };

        // Nothing changes between things that sleep.
        if ( !IsMoving( watched ) && !IsMoving( other ) ) {
            return;
        }

        for ( int index{}; index < contact.manifoldCount; ++index ) {
            const auto &manifold{ contact.manifolds[index] };
            auto middle{ b3Vec3_zero };
            f32 speed{};
            f32 impulse{};

            for ( int point{}; point < manifold.pointCount; ++point ) {
                middle = middle + manifold.points[point].anchorA;
                speed = glm::max( speed, -manifold.points[point].normalVelocity );
                impulse += kImpulseShare * manifold.points[point].totalNormalImpulse;
            }

            // Close, but not touching.
            if ( impulse <= 0.0f ) {
                continue;
            }

            const auto *owner{ mWorld.FindOwner( isFirst ? contact.shapeIdB : contact.shapeIdA ) };
            const auto actor{ owner ? owner->mActor : GetActorOf( other ) };
            const auto known{ mSpeeds.find( actor.mValue ) };
            const auto before{ known == mSpeeds.end() ? Speed{} : known->second };
            const auto point{ b3Body_GetWorldCenterOfMass( a ) + ( 1.0f / static_cast<f32>( manifold.pointCount ) ) * middle };

            // Box3D's normal points from the first body toward the second.
            mImpacts.push_back( {
                .mActor = GetActorOf( watched ),
                .mOther = actor,
                .mPoint = ToDouble3( point ),
                .mNormal = ToFloat3( manifold.normal ) * ( isFirst ? -1.0f : 1.0f ),
                .mSpeed = speed,
                .mImpulse = impulse,
                .mLinearVelocity = before.mLinear,
                .mAngularVelocity = before.mAngular,
                .mOtherInverseMass = b3Body_GetInverseMass( other ),
                .mInverseMass = b3Body_GetInverseMass( watched ),
            } );
        }
    }

    auto Box3DDestruction::TakeImpacts() -> eastl::vector<PhysicsImpact> {
        return eastl::exchange( mImpacts, {} );
    }

    auto Box3DDestruction::Wake( const PhysicsBounds &bounds ) -> void {
        const float3 center{ bounds.mCenter };
        const b3AABB box{
            .lowerBound = ToBox3D( center - bounds.mExtent ),
            .upperBound = ToBox3D( center + bounds.mExtent ),
        };

        // Collected first: waking changes what is searched.
        eastl::vector<b3BodyId> bodies{};
        const auto collect{ []( const b3ShapeId shape, void *context ) {
            if ( const auto body{ b3Shape_GetBody( shape ) }; b3Body_GetType( body ) != b3_staticBody ) {
                static_cast<eastl::vector<b3BodyId> *>( context )->push_back( body );
            }

            return true;
        } };
        static_cast<void>( b3World_OverlapAABB( mWorld.GetId(), box, Box3DQueryFilter{}.mLayers, collect, &bodies ) );

        for ( const auto body: bodies ) {
            b3Body_SetAwake( body, true );
        }
    }

    auto Box3DDestruction::FindStatic( const ShapeHandle &shape, const PhysicsPose &pose, const f32 distance ) const -> eastl::vector<u64> {
        MKT_BEGIN_PROFILER();
        eastl::vector<u64> found{};

        if ( !shape ) {
            return found;
        }

        const PhysicsQueryFilter standing{ .mStaticOnly = true };

        for ( const auto &primitive: static_cast<const Box3DShape &>( *shape ).GetPrimitives() ) {
            if ( primitive.mKind != Box3DPrimitive::Kind::eHull ) {
                continue;
            }

            const auto *corners{ b3GetHullPoints( primitive.mHull.get() ) };
            eastl::vector<b3Vec3> points( corners, corners + primitive.mHull->vertexCount );

            for ( auto &point: points ) {
                point = ToBox3D( pose.mRotation * ToFloat3( point ) );
            }

            const b3ShapeProxy hull{
                .points = points.data(),
                .count = static_cast<int>( points.size() ),
                .radius = distance,
            };

            for ( const auto data: mWorld.FindOverlaps( pose.mPosition, hull, { .mScene = &standing } ) ) {
                if ( eastl::find( found.begin(), found.end(), data ) == found.end() ) {
                    found.push_back( data );
                }
            }
        }

        return found;
    }
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D
