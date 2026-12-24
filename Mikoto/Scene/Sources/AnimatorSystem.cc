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

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Animation/AnimationWorld.hh>

#include <Core/Profiler.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Component.hh>
#include <Scene/Systems/AnimatorSystem.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    // Distances from the camera, in meters, for a character of usual size.
    static constexpr core::f32 kHalfRateDistance{ 35.0f };
    static constexpr core::f32 kQuarterRateDistance{ 70.0f };
    static constexpr core::f32 kRigDistance{ 45.0f };

    // The basis' rotation, without its scale.
    static auto GetRotation( const core::float4x4 &matrix ) -> core::quat {
        return glm::quat_cast( core::float3x3{
            glm::normalize( core::float3{ matrix[0] } ), glm::normalize( core::float3{ matrix[1] } ), glm::normalize( core::float3{ matrix[2] } ) } );
    }

    static auto GetWorldMatrix( const Actor &actor ) -> const core::float4x4 & {
        return actor.GetComponent<TransformComponent>().GetWorldTransform();
    }

    static auto GetRoot( const World &world, core::u64 actor ) -> core::u64 {
        for ( auto parent{ world.GetHierarchyParent( actor ) }; parent != 0; parent = world.GetHierarchyParent( actor ) ) {
            actor = parent;
        }

        return actor;
    }

    auto AnimatorSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eAnimation;
    }

    auto AnimatorSystem::OnClear( World &world ) -> void {
        world.GetAnimation().Clear();
    }

    auto AnimatorSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &world{ frame.mWorld };
        auto &animations{ world.GetAnimation() };
        const auto playing{ frame.mState == WorldState::ePlaying };
        const auto view{ world.GetRegistry().view<AnimatorComponent, TagComponent>() };

        for ( const auto [handle, component, tag]: view.each() ) {
            auto *animator{ animations.Find( component.GetAnimatorID() ) };
            const auto *actor{ animator ? world.FindByID( static_cast<core::u64>( tag.GetGuid() ) ) : nullptr };

            if ( !actor || animator->IsSuspended() ) {
                continue;
            }

            const auto detail{ playing ? GetDetail( world, *actor, component.GetAnimatorID() ) : animation::AnimationDetail{} };
            animator->SetDetail( detail );

            if ( auto *rig{ animator->GetRig() }; rig && detail.mSolvesRig ) {
                PlaceGoals( world, *actor, component, *rig );
                FindGround( world, *actor, *rig );
            }
        }

        animations.Update( frame.mTime.mDelta );

        if ( !playing || frame.mTime.mDelta <= 0.0f ) {
            return;
        }

        for ( const auto [handle, component, tag]: view.each() ) {
            const auto *animator{ component.HasRootMotion() ? animations.Find( component.GetAnimatorID() ) : nullptr };
            const auto step{ animator && animator->IsPlaying() ? animator->GetOutput().mRoot : animation::RootStep{} };

            if ( step.mTurn == 0.0f && step.mMove == core::float3{} ) {
                continue;
            }

            if ( auto *actor{ world.FindByID( static_cast<core::u64>( tag.GetGuid() ) ) } ) {
                MoveActor( world, *actor, step, frame.mTime.mDelta );
            }
        }
    }

    auto AnimatorSystem::GetDetail( const World &world, const Actor &actor, const core::u64 animator ) -> animation::AnimationDetail {
        const auto *camera{ world.GetMainCamera() };

        if ( !camera ) {
            return {};
        }

        const auto &matrix{ GetWorldMatrix( actor ) };
        const auto size{ glm::max( glm::length( core::float3{ matrix[1] } ), glm::epsilon<core::f32>() ) };
        const auto distance{ glm::distance( core::float3{ matrix[3] }, core::float3{ GetWorldMatrix( *camera )[3] } ) / size };

        return {
            .mInterval = distance > kQuarterRateDistance ? 4u : distance > kHalfRateDistance ? 2u : 1u,
            .mTurn = static_cast<core::u32>( animator ),
            .mSolvesRig = distance < kRigDistance,
        };
    }

    auto AnimatorSystem::PlaceGoals( const World &world, const Actor &actor, const AnimatorComponent &component, animation::RigInstance &rig ) -> void {
        const auto &matrix{ GetWorldMatrix( actor ) };

        for ( const auto &setting: rig.GetRig()->mGoals ) {
            const auto &goals{ component.GetGoals() };
            const auto goal{ eastl::find_if( goals.begin(), goals.end(), [&setting]( const AnimatorGoal &candidate ) {
                return candidate.mName == setting.mName;
            } ) };
            const auto *target{ goal != goals.end() && goal->mActor != 0 ? world.FindByID( goal->mActor ) : nullptr };

            // An actor that is gone lets the joint go; so does one that is switched off.
            const auto lost{ goal == goals.end() || ( goal->mActor != 0 && ( !target || !target->GetComponent<TagComponent>().IsActive() ) ) };

            if ( lost ) {
                rig.ClearTarget( setting.mName );
                continue;
            }

            const auto back{ glm::inverse( matrix ) };
            const auto place{ target ? core::float3{ GetWorldMatrix( *target )[3] } : core::float3{ goal->mPoint - world.GetOrigin() } };
            const auto rotation{ target ? glm::inverse( GetRotation( matrix ) ) * GetRotation( GetWorldMatrix( *target ) ) : core::quat{ 1.0f, 0.0f, 0.0f, 0.0f } };
            ( void )rig.SetTarget( setting.mName, {
                .mPosition = core::float3{ back * core::float4{ place, 1.0f } },
                .mRotation = rotation,
                .mWeight = glm::clamp( goal->mWeight, 0.0f, 1.0f ),
            } );
        }
    }

    auto AnimatorSystem::FindGround( const World &world, const Actor &actor, animation::RigInstance &rig ) -> void {
        const auto probes{ rig.GetProbes() };
        const auto *physics{ world.GetPhysics() };

        if ( probes.empty() ) {
            return;
        }

        const auto &matrix{ GetWorldMatrix( actor ) };
        const auto toModel{ glm::inverse( matrix ) };

        // The character doesn't stand on itself.
        struct Context {
            const World &mWorld;
            core::u64 mRoot{};
        };
        const Context context{ .mWorld = world, .mRoot = GetRoot( world, static_cast<core::u64>( actor.GetComponent<TagComponent>().GetGuid() ) ) };
        const physics::PhysicsQueryFilter filter{
            .mAccept = []( const void *data, const core::u64 candidate ) {
                const auto &self{ *static_cast<const Context *>( data ) };
                return GetRoot( self.mWorld, candidate ) != self.mRoot;
            },
            .mAcceptContext = &context,
        };

        for ( auto &probe: probes ) {
            probe.mHit = false;

            if ( !physics ) {
                continue;
            }

            // From as high as a step may be to as deep, straight along the character's own up.
            const core::float3 top{ matrix * core::float4{ probe.mFoot.x, probe.mReach, probe.mFoot.z, 1.0f } };
            const core::float3 way{ matrix * core::float4{ 0.0f, -2.0f * probe.mReach, 0.0f, 0.0f } };
            const auto hit{ physics->GetWorld().CastRay( { .mOrigin = world.GetOrigin() + core::double3{ top }, .mDirection = way }, filter ) };

            if ( hit.mHit ) {
                probe.mHit = true;
                probe.mHeight = probe.mReach * ( 1.0f - 2.0f * hit.mFraction );
                probe.mNormal = glm::normalize( core::float3{ toModel * core::float4{ hit.mNormal, 0.0f } } );
            }
        }
    }

    auto AnimatorSystem::MoveActor( World &world, Actor &actor, const animation::RootStep &step, const core::f32 seconds ) -> void {
        const auto move{ core::float3{ GetWorldMatrix( actor ) * core::float4{ step.mMove, 0.0f } } };

        // The character controller it belongs to walks, so walls still stop it; else the actor itself moves.
        auto *mover{ &actor };

        for ( auto *candidate{ &actor }; candidate; ) {
            if ( candidate->HasComponent<CharacterControllerComponent>() ) {
                mover = candidate;
                break;
            }

            const auto parent{ world.GetHierarchyParent( static_cast<core::u64>( candidate->GetComponent<TagComponent>().GetGuid() ) ) };
            candidate = parent != 0 ? world.FindByID( parent ) : nullptr;
        }

        auto &transform{ mover->GetComponent<TransformComponent>() };

        if ( step.mTurn != 0.0f ) {
            transform.SetRotation( transform.GetRotationQuat() * glm::angleAxis( step.mTurn, core::float3{ 0.0f, 1.0f, 0.0f } ) );
        }

        if ( mover->HasComponent<CharacterControllerComponent>() ) {
            mover->GetComponent<CharacterControllerComponent>().SetMoveVelocity( move / seconds );
            return;
        }

        const auto &relation{ mover->GetComponent<RelationComponent>() };
        const auto *parent{ relation.HasParent() ? world.FindByID( *relation.GetParent() ) : nullptr };
        const auto local{ parent ? glm::inverse( core::float3x3{ GetWorldMatrix( *parent ) } ) * move : move };
        transform.SetTranslation( transform.GetTranslation() + core::double3{ local } );
    }
}// namespace mikoto::scene
