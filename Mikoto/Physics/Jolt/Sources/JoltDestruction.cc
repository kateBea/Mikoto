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


#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>

#include <Core/Profiler.hh>

#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>
#include <Physics/Jolt/JoltUtility.hh>

namespace mikoto::physics::jolt {

    using namespace mikoto::core;

    // Static bodies that things rest on.
    class StaticFilter final : public JPH::BodyFilter {
    public:
        auto ShouldCollideLocked( const JPH::Body &body ) const -> bool override {
            return body.IsStatic() && !body.IsSensor();
        }
    };

    JoltDestruction::JoltDestruction( JoltPhysicsWorld &world )
        : mWorld{ world } {
    }

    auto JoltDestruction::Watch( const PhysicsActorID actor ) -> void {
        const auto index{ JoltPhysicsWorld::ToBodyID( actor ).GetIndex() };

        if ( index >= mWatched.size() ) {
            mWatched.resize( index + 1, false );
        }

        mWatched[index] = true;
    }

    auto JoltDestruction::Unwatch( const PhysicsActorID actor ) -> void {
        if ( const auto index{ JoltPhysicsWorld::ToBodyID( actor ).GetIndex() }; index < mWatched.size() ) {
            mWatched[index] = false;
        }
    }

    auto JoltDestruction::IsWatched( const JPH::Body &body ) const -> bool {
        const auto index{ body.GetID().GetIndex() };
        return index < mWatched.size() && mWatched[index];
    }

    auto JoltDestruction::Report( const JPH::Body &a, const JPH::Body &b, const JPH::ContactManifold &contact ) -> void {
        const bool watchesA{ IsWatched( a ) };
        const bool watchesB{ IsWatched( b ) };

        if ( ( !watchesA && !watchesB ) || contact.mRelativeContactPointsOn1.empty() ) {
            return;
        }

        auto middle{ JPH::Vec3::sZero() };

        for ( const auto point: contact.mRelativeContactPointsOn1 ) {
            middle += point;
        }

        const auto point{ contact.mBaseOffset + middle / static_cast<f32>( contact.mRelativeContactPointsOn1.size() ) };

        // Jolt's normal points from the first body toward the second.
        const auto speed{ -( b.GetPointVelocity( point ) - a.GetPointVelocity( point ) ).Dot( contact.mWorldSpaceNormal ) };

        if ( speed <= 0.0f ) {
            return;
        }

        const auto getInverseMass{ []( const JPH::Body &body ) { return body.IsDynamic() ? body.GetMotionProperties()->GetInverseMass() : 0.0f; } };
        const auto report{ [&]( const JPH::Body &watched, const JPH::Body &other, const JPH::Vec3 normal ) {
            const std::lock_guard lock{ mMutex };
            mImpacts.push_back( {
                .mActor = JoltPhysicsWorld::ToActorID( watched.GetID() ),
                .mOther = JoltPhysicsWorld::ToActorID( other.GetID() ),
                .mPoint = ToDouble3( point ),
                .mNormal = ToFloat3( normal ),
                .mSpeed = speed,
                .mLinearVelocity = ToFloat3( other.GetLinearVelocity() ),
                .mAngularVelocity = ToFloat3( other.GetAngularVelocity() ),
                .mOtherInverseMass = getInverseMass( other ),
                .mInverseMass = getInverseMass( watched ),
            } );
        } };

        if ( watchesA ) {
            report( a, b, -contact.mWorldSpaceNormal );
        }

        if ( watchesB ) {
            report( b, a, contact.mWorldSpaceNormal );
        }
    }

    auto JoltDestruction::TakeImpacts() -> eastl::vector<PhysicsImpact> {
        const std::lock_guard lock{ mMutex };
        return eastl::exchange( mImpacts, {} );
    }

    auto JoltDestruction::Wake( const PhysicsBounds &bounds ) -> void {
        const auto center{ ToJolt( bounds.mCenter ) };
        const auto extent{ ToJolt( bounds.mExtent ) };
        mWorld.GetBodyInterface().ActivateBodiesInAABox( JPH::AABox{ JPH::Vec3{ center } - extent, JPH::Vec3{ center } + extent }, {}, {} );
    }

    auto JoltDestruction::FindStatic( const ShapeHandle &shape, const PhysicsPose &pose, const f32 distance ) const -> eastl::vector<u64> {
        MKT_BEGIN_PROFILER();

        eastl::vector<u64> found{};
        const auto *native{ GetNativeShape( shape ) };

        if ( !native ) {
            return found;
        }

        // Shapes are placed by their centre of mass, and hits are told from the base.
        const auto base{ ToJolt( pose.mPosition ) };
        const auto place{ JPH::RMat44::sRotationTranslation( ToJolt( pose.mRotation ), base ).PreTranslated( native->GetCenterOfMass() ) };
        JPH::CollideShapeSettings settings{};
        settings.mMaxSeparationDistance = distance;
        JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector{};
        const auto &system{ mWorld.GetSystem() };
        system.GetNarrowPhaseQuery().CollideShape( native, JPH::Vec3::sOne(), place, settings, base, collector, {}, {}, StaticFilter{} );

        for ( const auto &hit: collector.mHits ) {
            const JPH::BodyLockRead lock{ system.GetBodyLockInterface(), hit.mBodyID2 };
            const auto data{ lock.Succeeded() ? lock.GetBody().GetUserData() : 0 };

            if ( data != 0 && eastl::find( found.begin(), found.end(), data ) == found.end() ) {
                found.push_back( data );
            }
        }

        return found;
    }
}// namespace mikoto::physics::jolt
