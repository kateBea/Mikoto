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

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

#include <Core/Profiler.hh>

#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>

namespace mikoto::physics::jolt {

    using namespace mikoto::core;

    // Every query skips triggers; static-only queries skip moving bodies too, and the filter's
    // own test ( actor layers ) sees the rest.
    class QueryFilter final : public JPH::BodyFilter {
    public:
        explicit QueryFilter( const PhysicsQueryFilter &filter )
            : mFilter{ filter } {
        }

        auto ShouldCollideLocked( const JPH::Body &body ) const -> bool override {
            return !body.IsSensor() && ( !mFilter.mStaticOnly || body.IsStatic() ) && mFilter.Accepts( body.GetUserData() );
        }

    private:
        const PhysicsQueryFilter &mFilter;
    };

    auto JoltPhysicsWorld::CastRay( const PhysicsRay &ray, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit {
        MKT_BEGIN_PROFILER();

        const JPH::RRayCast query{ ToJolt( ray.mOrigin ), ToJolt( ray.mDirection ) };
        const auto &system{ mSimulation->mPhysicsSystem };
        JPH::RayCastResult hit{};

        if ( !system.GetNarrowPhaseQuery().CastRay( query, hit, {}, {}, QueryFilter{ filter } ) ) {
            return {};
        }

        const JPH::BodyLockRead lock{ system.GetBodyLockInterface(), hit.mBodyID };

        if ( !lock.Succeeded() ) {
            return {};
        }

        const auto point{ query.GetPointOnRay( hit.mFraction ) };
        const auto normal{ lock.GetBody().GetWorldSpaceSurfaceNormal( hit.mSubShapeID2, point ) };

        return PhysicsRayHit{
            .mActor = ToActorID( hit.mBodyID ),
            .mUserData = lock.GetBody().GetUserData(),
            .mPosition = ToDouble3( point ),
            .mNormal = ToFloat3( normal ),
            .mFraction = hit.mFraction,
            .mHit = true,
        };
    }

    // A shape cast: the sphere moves from the ray's origin along its direction. Points come back
    // relative to the base offset ( the origin ), which keeps them precise in large worlds.
    auto JoltPhysicsWorld::CastSphere( const PhysicsRay &ray, const core::f32 radius, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit {
        MKT_BEGIN_PROFILER();
        JPH::SphereShape sphere{ radius };
        sphere.SetEmbedded();

        const auto origin{ ToJolt( ray.mOrigin ) };
        const JPH::RShapeCast cast{ &sphere, JPH::Vec3::sOne(), JPH::RMat44::sTranslation( origin ), ToJolt( ray.mDirection ) };
        const auto &system{ mSimulation->mPhysicsSystem };
        JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector{};
        system.GetNarrowPhaseQuery().CastShape( cast, JPH::ShapeCastSettings{}, origin, collector, {}, {}, QueryFilter{ filter } );

        if ( !collector.HadHit() ) {
            return {};
        }

        const auto &hit{ collector.mHit };
        const JPH::BodyLockRead lock{ system.GetBodyLockInterface(), hit.mBodyID2 };

        if ( !lock.Succeeded() ) {
            return {};
        }

        // The penetration axis points from the sphere into the body; the surface normal opposes it.
        return PhysicsRayHit{
            .mActor = ToActorID( hit.mBodyID2 ),
            .mUserData = lock.GetBody().GetUserData(),
            .mPosition = ToDouble3( origin + hit.mContactPointOn2 ),
            .mNormal = ToFloat3( -hit.mPenetrationAxis.NormalizedOr( JPH::Vec3::sAxisY() ) ),
            .mFraction = hit.mFraction,
            .mHit = true,
        };
    }

    auto JoltPhysicsWorld::OverlapSphere( const core::double3 &center, const core::f32 radius, const PhysicsQueryFilter &filter, eastl::vector<core::u64> &userData ) const -> void {
        MKT_BEGIN_PROFILER();
        JPH::SphereShape sphere{ radius };
        sphere.SetEmbedded();

        const auto origin{ ToJolt( center ) };
        const auto &system{ mSimulation->mPhysicsSystem };
        JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector{};
        system.GetNarrowPhaseQuery().CollideShape( &sphere, JPH::Vec3::sOne(), JPH::RMat44::sTranslation( origin ), JPH::CollideShapeSettings{}, origin, collector, {}, {},
            QueryFilter{ filter } );

        for ( const auto &hit: collector.mHits ) {
            const JPH::BodyLockRead lock{ system.GetBodyLockInterface(), hit.mBodyID2 };
            const auto data{ lock.Succeeded() ? lock.GetBody().GetUserData() : 0 };

            // A body with several touching shapes reports each one.
            if ( data != 0 && eastl::find( userData.begin(), userData.end(), data ) == userData.end() ) {
                userData.push_back( data );
            }
        }
    }

    JoltDebugDraw::JoltDebugDraw( JoltPhysicsWorld &world )
        : mWorld{ world } {
    }

#if defined( JPH_DEBUG_RENDERER )
    class PhysicsDebugSelectionFilter final : public JPH::BodyDrawFilter {
    public:
        explicit PhysicsDebugSelectionFilter( const core::u64 entity )
            : mEntity{ entity } {
        }

        MKT_NODISCARD auto ShouldDraw( const JPH::Body &body ) const -> bool override {
            return mEntity != 0 && body.GetUserData() == mEntity;
        }

    private:
        core::u64 mEntity{};
    };

    // Shapes in the editor's colours: green while awake or static, red while asleep.
    static const JPH::Color kAwakeColor{ 144, 238, 144 };

    auto JoltDebugDraw::Draw( IPhysicsDebugRenderer &target, const PhysicsDebugDrawSettings &settings, const core::double3 &camera ) -> void {
        MKT_BEGIN_PROFILER();
        auto *renderer{ mWorld.GetEngine().GetDebugRenderer() };

        if ( !renderer || !settings.mEnabled ) {
            return;
        }

        renderer->Bind( &target );
        renderer->SetCameraPos( ToJolt( camera ) );

        auto &system{ mWorld.GetSystem() };
        JPH::BodyManager::DrawSettings drawSettings{};

        // Shapes are drawn below with editor colours; Jolt's colours stay for axes,
        // velocities and constraints.
        drawSettings.mDrawShape = false;
        drawSettings.mDrawShapeWireframe = true;
        drawSettings.mDrawBoundingBox = settings.mBoundingBoxes;
        drawSettings.mDrawWorldTransform = settings.mBodyAxes;
        drawSettings.mDrawCenterOfMassTransform = settings.mCenterOfMass;
        drawSettings.mDrawVelocity = settings.mVelocities;

        const PhysicsDebugSelectionFilter filter{ settings.mSelectedEntity };
        system.DrawBodies( drawSettings, renderer, settings.mSelectedOnly ? &filter : nullptr );

        if ( settings.mShapes ) {
            JPH::BodyIDVector bodies{};
            system.GetBodies( bodies );

            for ( const auto &id: bodies ) {
                const auto *body{ mWorld.GetBody( JoltPhysicsWorld::ToActorID( id ) ) };

                if ( !body || body->IsSoftBody() || !body->IsInBroadPhase() || ( settings.mSelectedOnly && !filter.ShouldDraw( *body ) ) ) {
                    continue;
                }

                const auto color{ body->IsStatic() || body->IsActive() ? kAwakeColor : JPH::Color::sRed };
                body->GetShape()->Draw( renderer, body->GetCenterOfMassTransform(), JPH::Vec3::sReplicate( 1.0f ), color, false, true );
            }
        }

        if ( settings.mConstraints ) {
            system.DrawConstraints( renderer );
        }

        if ( settings.mConstraintLimits ) {
            system.DrawConstraintLimits( renderer );
        }

        if ( settings.mConstraintFrames ) {
            system.DrawConstraintReferenceFrame( renderer );
        }

        renderer->Bind( nullptr );
    }

    MKT_NODISCARD static auto ToColor( JPH::ColorArg color ) -> core::float4 {
        constexpr core::f32 kInverseByte{ 1.0f / 255.0f };

        return core::float4{ color.r, color.g, color.b, color.a } * kInverseByte;
    }

    auto JoltDebugRendererAdapter::Bind( IPhysicsDebugRenderer *target ) -> void {
        mTarget = target;
    }

    auto JoltDebugRendererAdapter::DrawLine( JPH::RVec3Arg from, JPH::RVec3Arg to, JPH::ColorArg color ) -> void {
        if ( mTarget ) {
            mTarget->DrawLine( ToDouble3( from ), ToDouble3( to ), ToColor( color ) );
        }
    }

    auto JoltDebugRendererAdapter::DrawTriangle( JPH::RVec3Arg a, JPH::RVec3Arg b, JPH::RVec3Arg c, JPH::ColorArg color, ECastShadow ) -> void {
        if ( mTarget ) {
            mTarget->DrawTriangle( ToDouble3( a ), ToDouble3( b ), ToDouble3( c ), ToColor( color ) );
        }
    }

    auto JoltDebugRendererAdapter::DrawText3D( JPH::RVec3Arg position, const std::string_view &text, JPH::ColorArg color, const float height ) -> void {
        if ( mTarget ) {
            mTarget->DrawText3D( ToDouble3( position ), eastl::string_view{ text.data(), text.size() }, ToColor( color ), height );
        }
    }
#else
    auto JoltDebugDraw::Draw( IPhysicsDebugRenderer &, const PhysicsDebugDrawSettings &, const core::double3 & ) -> void {
    }
#endif
}// namespace mikoto::physics::jolt
