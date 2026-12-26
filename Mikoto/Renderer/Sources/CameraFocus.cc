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
#include <glm/gtc/matrix_transform.hpp>

#include <Animation/Animator.hh>

#include <Scene/Components/AnimationComponents.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/World.hh>

#include <Renderer/Core/CameraFocus.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    // A change this large, as a share of 1 / distance, is something else coming into focus; smaller
    // ones are the same thing moving, and are followed at once.
    static constexpr f32 kRefocusShare{ 0.1f };
    // Smaller changes than this nobody sees. They would only restart a path-traced picture.
    static constexpr f32 kUnseenShare{ 0.002f };
    // CameraFocus::mSmoothing is the time after which 95% of the way is done: three time constants.
    static constexpr f32 kSmoothingConstants{ 3.0f };
    static constexpr f32 kMinimumDistance{ 0.001f };
    static constexpr f64 kLongestStep{ 0.25 };

    auto GetActorFocusDistance( const scene::World &world, const scene::Camera &camera ) -> eastl::optional<f32> {
        const auto &focus{ camera.GetDepthOfFieldSettings().mFocus };
        const auto *actor{ focus.mActor != 0 ? world.FindByID( focus.mActor ) : nullptr };

        if ( !actor ) {
            return eastl::nullopt;
        }

        auto place{ actor->GetComponent<scene::TransformComponent>().GetWorldTransform() };

        if ( !focus.mJoint.empty() && actor->HasComponent<scene::AnimatorComponent>() ) {
            const auto *animator{ world.GetAnimation().Find( actor->GetComponent<scene::AnimatorComponent>().GetAnimatorID() ) };
            const auto joint{ animator ? animator->FindJoint( focus.mJoint ) : -1 };

            if ( joint >= 0 && as<usize>( joint ) < animator->GetJointModelMatrices().size() ) {
                place *= animator->GetJointModelMatrices()[as<usize>( joint )];
            }
        }

        // View space looks along -Z.
        const auto point{ camera.GetViewMatrix() * ( place * float4{ focus.mOffset, 1.0f } ) };
        return -point.z > kMinimumDistance ? eastl::optional<f32>{ -point.z } : eastl::nullopt;
    }

    auto CameraFocusTracker::FindDistance( const scene::World *world, const scene::Camera &camera, const eastl::optional<f32> measured ) -> eastl::optional<f32> {
        const auto &settings{ camera.GetDepthOfFieldSettings() };

        switch ( settings.mFocus.mMode ) {
            case scene::CameraFocusMode::eActor:
                return world ? GetActorFocusDistance( *world, camera ) : eastl::nullopt;
            case scene::CameraFocusMode::eScreen:
                return measured;
            default:
                return settings.mFocusDistance;
        }
    }

    auto CameraFocusTracker::Update( const scene::World *world, const scene::Camera *camera, const eastl::optional<f32> measured, const f64 time ) -> void {
        const auto step{ as<f32>( glm::clamp( time - mTime, 0.0, kLongestStep ) ) };
        mTime = time;

        if ( !camera ) {
            mCamera = nullptr;
            mHasTarget = false;
            return;
        }

        const auto &settings{ camera->GetDepthOfFieldSettings() };
        const auto &focus{ settings.mFocus };

        if ( camera != mCamera || focus.mMode != mMode ) {
            mCamera = camera;
            mMode = focus.mMode;
            mHasTarget = false;
        }

        const auto wanted{ FindDistance( world, *camera, measured ) };

        // Nothing to focus on: the last distance stays, or the camera's own before there was one.
        if ( !wanted ) {
            if ( !mHasTarget ) {
                mDistance = mTarget = settings.mFocusDistance;
            }
        }
        else if ( !mHasTarget || focus.mMode == scene::CameraFocusMode::eDistance ) {
            // The first distance, and one set by hand, a script or a sequence, is there at once.
            mDistance = mTarget = glm::max( *wanted, kMinimumDistance );
            mHasTarget = true;
            mWait = 0.0f;
        }
        else {
            // | 1 / a - 1 / b | b, for the target b.
            const auto change{ glm::abs( mTarget / glm::max( *wanted, kMinimumDistance ) - 1.0f ) };

            mWait = change > kRefocusShare ? mWait + step : 0.0f;

            if ( change > kRefocusShare ? mWait >= focus.mDelay : change > kUnseenShare ) {
                mTarget = glm::max( *wanted, kMinimumDistance );
                mWait = 0.0f;
            }
        }

        const auto share{ focus.mSmoothing > 0.0f ? 1.0f - std::exp( -step * kSmoothingConstants / focus.mSmoothing ) : 1.0f };
        const auto distance{ 1.0f / glm::mix( 1.0f / mDistance, 1.0f / mTarget, share ) };
        mDistance = glm::abs( mTarget / distance - 1.0f ) > kUnseenShare ? distance : mTarget;
    }

    auto CameraFocusTracker::GetDistance() const -> f32 {
        return mDistance;
    }
}
