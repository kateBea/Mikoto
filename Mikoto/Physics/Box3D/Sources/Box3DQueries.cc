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

#include <Physics/Box3D/Box3DPhysicsWorld.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>

#include <Physics/Box3D/Box3DUtility.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // What b3CastResultFcn returns to go on as if a shape weren't there.
    static constexpr f32 kSkipShape{ -1.0f };

    static constexpr b3ShapeProxy kPoint{
        .points = &b3Vec3_zero,
        .count = 1,
    };

    /** Whose the shape is, or null for one the query doesn't see. */
    static auto Accept( const Box3DPhysicsWorld &world, const Box3DQueryFilter &filter, const b3ShapeId shape ) -> const Box3DShapeOwner * {
        const auto *owner{ world.FindOwner( shape ) };

        if ( !owner || b3Shape_IsSensor( shape ) ) {
            return nullptr;
        }

        const auto body{ b3Shape_GetBody( shape ) };

        if ( B3_ID_EQUALS( body, filter.mIgnored ) ) {
            return nullptr;
        }

        const auto *scene{ filter.mScene };
        return !scene || ( ( !scene->mStaticOnly || b3Body_GetType( body ) == b3_staticBody ) && scene->Accepts( owner->mUserData ) ) ? owner : nullptr;
    }

    struct Box3DCast {
        const Box3DPhysicsWorld &mWorld;
        const Box3DQueryFilter &mFilter;
        PhysicsRayHit mHit{};
    };

    // Returning the fraction clips the cast there, so later calls only report nearer hits.
    static auto OnCast( const b3ShapeId shape, const b3Pos point, const b3Vec3 normal, const float fraction, uint64_t, int, int, void *context ) -> float {
        auto &cast{ *static_cast<Box3DCast *>( context ) };
        const auto *owner{ Accept( cast.mWorld, cast.mFilter, shape ) };

        if ( !owner ) {
            return kSkipShape;
        }

        cast.mHit = {
            .mActor = owner->mActor,
            .mUserData = owner->mUserData,
            .mPosition = ToDouble3( point ),
            .mNormal = ToFloat3( normal ),
            .mFraction = fraction,
            .mHit = true,
        };
        return fraction;
    }

    auto Box3DPhysicsWorld::Cast( const double3 &origin, const b3ShapeProxy &shape, const float3 &way, const Box3DQueryFilter &filter ) const -> PhysicsRayHit {
        Box3DCast cast{ .mWorld = *this, .mFilter = filter };

        if ( shape.count == 1 && shape.radius == 0.0f ) {
            static_cast<void>( b3World_CastRay( mWorld, ToBox3D( origin ), ToBox3D( way ), filter.mLayers, &OnCast, &cast ) );
        }
        else {
            static_cast<void>( b3World_CastShape( mWorld, ToBox3D( origin ), &shape, ToBox3D( way ), filter.mLayers, &OnCast, &cast ) );
        }

        // Inside a shape there is no surface: it is met head on.
        if ( cast.mHit.mHit && cast.mHit.mNormal == float3{} && way != float3{} ) {
            cast.mHit.mNormal = -glm::normalize( way );
        }

        return cast.mHit;
    }

    auto Box3DPhysicsWorld::CastRay( const PhysicsRay &ray, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit {
        MKT_BEGIN_PROFILER();
        return Cast( ray.mOrigin, kPoint, ray.mDirection, { .mScene = &filter } );
    }

    auto Box3DPhysicsWorld::CastSphere( const PhysicsRay &ray, const f32 radius, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit {
        MKT_BEGIN_PROFILER();
        auto sphere{ kPoint };
        sphere.radius = radius;
        return Cast( ray.mOrigin, sphere, ray.mDirection, { .mScene = &filter } );
    }

    struct Box3DOverlap {
        const Box3DPhysicsWorld &mWorld;
        const Box3DQueryFilter &mFilter;
        eastl::vector<u64> mUserData{};
    };

    static auto OnOverlap( const b3ShapeId shape, void *context ) -> bool {
        auto &overlap{ *static_cast<Box3DOverlap *>( context ) };
        const auto *owner{ Accept( overlap.mWorld, overlap.mFilter, shape ) };

        // A body with several touching shapes counts once.
        if ( owner && owner->mUserData != 0 && eastl::find( overlap.mUserData.begin(), overlap.mUserData.end(), owner->mUserData ) == overlap.mUserData.end() ) {
            overlap.mUserData.push_back( owner->mUserData );
        }

        return true;
    }

    auto Box3DPhysicsWorld::FindOverlaps( const double3 &origin, const b3ShapeProxy &shape, const Box3DQueryFilter &filter ) const -> eastl::vector<u64> {
        Box3DOverlap overlap{ .mWorld = *this, .mFilter = filter };
        static_cast<void>( b3World_OverlapShape( mWorld, ToBox3D( origin ), &shape, filter.mLayers, &OnOverlap, &overlap ) );
        return eastl::move( overlap.mUserData );
    }

    auto Box3DPhysicsWorld::OverlapSphere( const double3 &center, const f32 radius, const PhysicsQueryFilter &filter, eastl::vector<u64> &userData ) const -> void {
        MKT_BEGIN_PROFILER();
        auto sphere{ kPoint };
        sphere.radius = radius;

        for ( const auto data: FindOverlaps( center, sphere, { .mScene = &filter } ) ) {
            if ( eastl::find( userData.begin(), userData.end(), data ) == userData.end() ) {
                userData.push_back( data );
            }
        }
    }
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D
