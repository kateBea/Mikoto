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

#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/RenderingComponents.hh>
#include <Scene/Systems/SpringArmSystem.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    // A blocked arm eases back out at this rate per second, so it doesn't snap past every pole;
    // it pulls in at once, so the camera never shows the inside of a wall.
    static constexpr core::f32 kArmReleaseSpeed{ 6.0f };

    // The shoulder counts as blocked once a wall takes this share of its offset; auto swap then
    // moves to the other side if that one is clearer.
    static constexpr core::f32 kShoulderBlockedFraction{ 0.5f };

    // The arm never collides shorter than this, so the camera stays off the target's head.
    static constexpr core::f32 kNearestArm{ 0.3f };

    static constexpr core::float3 kUp{ 0.0f, 1.0f, 0.0f };

    // A target's position as moved this update: physics and late scripts set local poses, and the
    // world poses follow only at the next transform pass.
    static auto GetCurrentPosition( World &world, Actor &target ) -> core::double3 {
        const auto &transform{ target.GetComponent<TransformComponent>() };
        const auto &relation{ target.GetComponent<RelationComponent>() };
        const auto *parent{ relation.HasParent() ? world.FindByID( *relation.GetParent() ) : nullptr };
        const auto local{ transform.GetLocalPose() };

        return parent ? parent->GetComponent<TransformComponent>().GetWorldPose().Compose( local ).mPosition : local.mPosition;
    }

    // How far a sphere swept from @p origin along @p ray gets before a static collider; the full
    // length when nothing is in the way or there's no physics.
    static auto Sweep( const physics::PhysicsSceneBridge *physics, const core::double3 &origin, const core::float3 &ray, core::f32 radius ) -> core::f32 {
        const auto length{ glm::length( ray ) };

        if ( !physics || length <= 0.0f ) {
            return length;
        }

        const physics::PhysicsRay cast{ .mOrigin = origin, .mDirection = ray };
        const auto hit{ radius > 0.0f ? physics->GetWorld().CastSphere( cast, radius, { .mStaticOnly = true } )
                                      : physics->GetWorld().CastRay( cast, { .mStaticOnly = true } ) };

        return hit.mHit ? hit.mFraction * length : length;
    }

    // Moves @p value toward @p target by @p step at most.
    static auto MoveTowards( core::f32 value, core::f32 target, core::f32 step ) -> core::f32 {
        return value < target ? glm::min( value + step, target ) : glm::max( value - step, target );
    }

    auto SpringArmSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::ePublish;
    }

    auto SpringArmSystem::Update( WorldFrame & ) -> void {
    }

    auto SpringArmSystem::Detach( World & ) -> void {
        mStates.clear();
    }

    auto SpringArmSystem::LateUpdate( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        // Editing leaves cameras where they were placed; the next Play starts the arms afresh.
        if ( frame.mState == WorldState::eIdle ) {
            mStates.clear();
            return;
        }

        auto &world{ frame.mWorld };
        bool moved{};

        for ( auto [entity, arm, tag]: world.GetRegistry().view<SpringArmComponent, TagComponent>().each() ) {
            if ( tag.IsActive() ) {
                moved |= UpdateArm( world, static_cast<core::u64>( tag.GetGuid() ), arm, frame.mTime.mDelta );
            }
        }

        frame.mTransformsChanged |= moved;
    }

    auto SpringArmSystem::UpdateArm( World &world, core::u64 id, SpringArmComponent &arm, core::f32 dt ) -> bool {
        auto *camera{ world.FindByID( id ) };
        auto *target{ arm.mTarget != 0 ? world.FindByID( arm.mTarget ) : nullptr };

        if ( !camera || !target || target == camera ) {
            return false;
        }

        auto &state{ mStates[id] };
        const core::double3 focus{ GetCurrentPosition( world, *target ) + core::double3{ kUp * arm.mPivotHeight } };
        const auto *physics{ world.GetPhysics() };

        if ( !state.mStarted ) {
            state = ArmState{
                .mPivot = focus,
                .mSide = arm.mRightShoulder ? 1.0f : -1.0f,
                .mLength = arm.mArmLength,
                .mBaseFieldOfView = camera->HasComponent<CameraComponent>() ? camera->GetComponent<CameraComponent>().GetCamera().GetFOV() : 0.0f,
                .mStarted = true,
            };
        }

        // Lag: an exponential approach, the same at any frame rate.
        const auto follow{ arm.mFollowSpeed > 0.0f ? 1.0f - std::exp( -arm.mFollowSpeed * dt ) : 1.0f };
        state.mPivot += ( focus - state.mPivot ) * static_cast<core::f64>( follow );

        // Aim framing, blended linearly over its time.
        const auto aimStep{ arm.mAimBlendTime > 0.0f ? dt / arm.mAimBlendTime : 1.0f };
        state.mAim = MoveTowards( state.mAim, arm.mAiming ? 1.0f : 0.0f, aimStep );

        // The arm's frame: behind the view ( the camera looks along -direction ), right of it.
        const auto yaw{ glm::radians( arm.mYaw ) };
        const auto pitch{ glm::radians( arm.mPitch ) };
        const core::float3 direction{ std::sin( yaw ) * std::cos( pitch ), -std::sin( pitch ), std::cos( yaw ) * std::cos( pitch ) };
        const core::float3 right{ std::cos( yaw ), 0.0f, -std::sin( yaw ) };

        const auto length{ glm::mix( arm.mArmLength, arm.mAimArmLength, state.mAim ) };
        const auto shoulder{ glm::mix( arm.mShoulderOffset, arm.mAimShoulderOffset, state.mAim ) };
        const auto zoom{ arm.mMaxArmLength > arm.mMinArmLength ? ( arm.mArmLength - arm.mMinArmLength ) / ( arm.mMaxArmLength - arm.mMinArmLength ) : 0.0f };
        const auto height{ kUp * glm::mix( arm.mHeightNear, arm.mHeightFar, glm::clamp( zoom, 0.0f, 1.0f ) ) };
        const auto radius{ arm.mCollision ? arm.mProbeRadius : 0.0f };
        const auto *collider{ arm.mCollision ? physics : nullptr };

        // The side: the chosen shoulder, or the other one while a wall blocks it and that one is clearer.
        auto side{ arm.mRightShoulder ? 1.0f : -1.0f };

        if ( collider && arm.mAutoSwapShoulder && shoulder > 0.0f ) {
            const auto reach{ Sweep( collider, state.mPivot, right * ( shoulder * side ), radius ) };

            if ( reach < shoulder * kShoulderBlockedFraction && Sweep( collider, state.mPivot, right * ( -shoulder * side ), radius ) > reach ) {
                side = -side;
            }
        }

        const auto sideStep{ arm.mShoulderSwapTime > 0.0f ? 2.0f * dt / arm.mShoulderSwapTime : 2.0f };
        state.mSide = MoveTowards( state.mSide, side, sideStep );

        // The shoulder shift, shortened by a wall beside the target, then the arm behind it.
        auto shift{ right * ( shoulder * state.mSide ) + height };

        if ( collider ) {
            const auto shiftLength{ glm::length( shift ) };

            if ( shiftLength > 0.0f ) {
                shift *= Sweep( collider, state.mPivot, shift, radius ) / shiftLength;
            }
        }

        const core::double3 pivot{ state.mPivot + core::double3{ shift } };
        const auto reach{ collider ? glm::max( kNearestArm, Sweep( collider, pivot, direction * length, radius ) ) : length };
        const auto release{ 1.0f - std::exp( -kArmReleaseSpeed * dt ) };
        state.mLength = reach < state.mLength ? reach : state.mLength + ( reach - state.mLength ) * release;

        // The camera: at the arm's end, looking along the arm ( Euler YXZ: yaw, then pitch ), rolled
        // about its own view axis ( local -Z ), so a positive roll leans the view's up to the right.
        const auto rotation{ glm::angleAxis( yaw, kUp ) * glm::angleAxis( glm::radians( arm.mPitch ), core::float3{ 1.0f, 0.0f, 0.0f } ) *
                             glm::angleAxis( glm::radians( arm.mRoll ), core::float3{ 0.0f, 0.0f, -1.0f } ) };
        const auto scale{ camera->GetComponent<TransformComponent>().GetScale() };
        world.SetActorWorldPose( camera->Get(), pivot + core::double3{ direction * state.mLength }, rotation, scale );

        if ( camera->HasComponent<CameraComponent>() ) {
            const auto base{ arm.mFieldOfView > 0.0f ? arm.mFieldOfView : state.mBaseFieldOfView };

            if ( base > 0.0f ) {
                auto &lens{ camera->GetComponent<CameraComponent>().GetCamera() };
                const auto fieldOfView{ glm::mix( base, arm.mAimFieldOfView, state.mAim ) };

                if ( lens.GetFOV() != fieldOfView ) {
                    lens.SetFieldOfView( fieldOfView );
                }
            }
        }

        return true;
    }
}// namespace mikoto::scene
