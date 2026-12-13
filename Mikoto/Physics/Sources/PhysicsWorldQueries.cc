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

#include <Physics/PhysicsWorldInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;
    using namespace mikoto::scene;

    auto PhysicsWorld::DrawPhysics( JPH::DebugRenderer *renderer, const PhysicsDebugDrawSettings &settings ) -> void {
        MKT_BEGIN_PROFILER();
#ifdef JPH_DEBUG_RENDERER
        if ( !mIsInitialized || !renderer || !settings.mEnabled ) {
            return;
        }

        JPH::BodyManager::DrawSettings drawSettings{};

        // Draw shapes below with editor colors; keep Jolt's colors for axes,
        // velocities and constraints.
        drawSettings.mDrawShape = false;
        drawSettings.mDrawShapeWireframe = true;
        drawSettings.mDrawBoundingBox = settings.mBoundingBoxes;
        drawSettings.mDrawWorldTransform = settings.mBodyAxes;
        drawSettings.mDrawCenterOfMassTransform = settings.mCenterOfMass;
        drawSettings.mDrawVelocity = settings.mVelocities;

        const PhysicsDebugSelectionFilter filter{ settings.mSelectedEntity };
        mSimulationInfo->mPhysicsSystem.DrawBodies( drawSettings, renderer, settings.mSelectedOnly ? &filter : nullptr );

        if ( settings.mShapes ) {
            for ( const auto &[entity, state]: mEntityBodies ) {
                const auto *body{ GetJoltBody( state.mBodyID ) };

                if ( !body || !body->IsInBroadPhase() || ( settings.mSelectedOnly && !filter.ShouldDraw( *body ) ) ) {
                    continue;
                }

                const JPH::Color color{ body->IsStatic() || body->IsActive() ? JPH::Color{ 144, 238, 144 } : JPH::Color::sRed };
                body->GetShape()->Draw( renderer, body->GetCenterOfMassTransform(), JPH::Vec3::sReplicate( 1 ), color, false, true );
            }
        }

        if ( settings.mConstraints ) {
            mSimulationInfo->mPhysicsSystem.DrawConstraints( renderer );
        }

        if ( settings.mConstraintLimits ) {
            mSimulationInfo->mPhysicsSystem.DrawConstraintLimits( renderer );
        }

        if ( settings.mConstraintFrames ) {
            mSimulationInfo->mPhysicsSystem.DrawConstraintReferenceFrame( renderer );
        }


#endif// JPH_DEBUG_RENDERER
    }

    auto PhysicsWorld::CastRay( const RayCast &ray, bool staticOnly ) const -> RayCastHit {
        class QueryFilter final : public JPH::BodyFilter {
        public:
            explicit QueryFilter( bool onlyStatic ) : mStaticOnly{ onlyStatic } {
            }

            auto ShouldCollideLocked( const JPH::Body &body ) const -> bool override {
                return !body.IsSensor() && ( !mStaticOnly || body.IsStatic() );
            }

        private:
            bool mStaticOnly{};
        };

        if ( !mSimulationInfo ) {
            return {};
        }

        // Rays and hits are relative to the world's origin, like the scene's float matrices.
        const JPH::RRayCast query{ FromRelative( ray.GetOrigin() ), GetFloat3F( ray.GetDirection() ) };
        const auto &system{ mSimulationInfo->mPhysicsSystem };
        JPH::RayCastResult hit{};

        if ( !system.GetNarrowPhaseQuery().CastRay( query, hit, {}, {}, QueryFilter{ staticOnly } ) ) {
            return {};
        }

        const JPH::BodyLockRead lock{ system.GetBodyLockInterface(), hit.mBodyID };

        if ( !lock.Succeeded() ) {
            return {};
        }

        const auto point{ query.GetPointOnRay( hit.mFraction ) };
        const auto normal{ lock.GetBody().GetWorldSpaceSurfaceNormal( hit.mSubShapeID2, point ) };

        RayCastHit result{};
        result.SetPosition( ToRelative( point ) );
        result.SetNormal( { normal.GetX(), normal.GetY(), normal.GetZ() } );
        result.SetFraction( hit.mFraction );
        result.SetHit( true );
        return result;
    }
}// namespace mikoto::physics
