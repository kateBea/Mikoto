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

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>

#include <Core/Profiler.hh>

#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>

namespace mikoto::physics::jolt {

    using namespace mikoto::core;

    auto JoltPhysicsWorld::CastRay( const PhysicsRay &ray, const PhysicsQueryFilter &filter ) const -> PhysicsRayHit {
        class QueryFilter final : public JPH::BodyFilter {
        public:
            explicit QueryFilter( const bool staticOnly )
                : mStaticOnly{ staticOnly } {
            }

            auto ShouldCollideLocked( const JPH::Body &body ) const -> bool override {
                return !body.IsSensor() && ( !mStaticOnly || body.IsStatic() );
            }

        private:
            bool mStaticOnly{};
        };

        MKT_BEGIN_PROFILER();

        const JPH::RRayCast query{ ToJolt( ray.mOrigin ), ToJolt( ray.mDirection ) };
        const auto &system{ mSimulation->mPhysicsSystem };
        JPH::RayCastResult hit{};

        if ( !system.GetNarrowPhaseQuery().CastRay( query, hit, {}, {}, QueryFilter{ filter.mStaticOnly } ) ) {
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
