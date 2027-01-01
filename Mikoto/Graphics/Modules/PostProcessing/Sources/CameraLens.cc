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

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Animation/Animator.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Modules/PostProcessing/CameraLens.hh>

#include <Scene/Components/AnimationComponents.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Exposure.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;

    // =================================================
    // The lens
    // =================================================

    static constexpr core::f32 kMetersPerMillimeter{ 0.001f };
    static constexpr core::f32 kPercent{ 0.01f };

    // A blur of this radius or less is a sharp pixel.
    static constexpr core::f32 kSharpRadius{ 1.0f };

    // The ranges a lens is held to, whatever the settings hold.
    static constexpr core::f32 kMinFocalLength{ 1.0f };// millimetres
    static constexpr core::f32 kMaxFocalLength{ 300.0f };
    static constexpr core::f32 kMinFStop{ 0.7f };
    static constexpr core::f32 kMinFocusMargin{ 0.001f };// metres beyond the focal length
    static constexpr core::u32 kMinBladeCount{ 3 };
    static constexpr core::u32 kMaxBladeCount{ 16 };

    auto GetCameraLens( const scene::DepthOfFieldSettings &settings, const core::f32 focusDistance ) -> CameraLens {
        const auto widest{ std::max( settings.mMaxAperture, kMinFStop ) };
        const auto fStop{ std::max( settings.mAperture, widest ) };
        const auto focalLength{ std::clamp( settings.mFocalLength, kMinFocalLength, kMaxFocalLength ) * kMetersPerMillimeter };

        // The blades are as round as set at the widest opening; stopping down shows them.
        const auto opening{ std::clamp( settings.mMaxAperture / fStop, 0.0f, 1.0f ) };

        return CameraLens{
            .mFocalLength = focalLength,
            .mFocusDistance = std::max( focusDistance, focalLength + kMinFocusMargin ),
            .mApertureRadius = focalLength / ( 2.0f * fStop ),// N = f / D
            .mBladeCount = static_cast<core::f32>( std::clamp( settings.mBladeCount, kMinBladeCount, kMaxBladeCount ) ),
            .mBladeCurvature = std::clamp( settings.mBladeCurvature, 0.0f, 1.0f ) * opening * opening,
            .mBladeRotation = glm::radians( settings.mBladeRotation ),
        };
    }

    auto FocusReading::GetBlur( const core::f32 distance ) const -> core::f32 {
        return distance > 0.0f ? std::clamp( mBlurAtInfinity * ( 1.0f - mDistance / distance ), -mLargestBlur, mLargestBlur ) : 0.0f;
    }

    auto GetFocusReading( const scene::DepthOfFieldSettings &settings, const core::f32 focusDistance, const core::f32 width ) -> FocusReading {
        const auto lens{ GetCameraLens( settings, focusDistance ) };

        // The disk of a point infinitely far away has the radius R f / ( focus - f ) on the sensor, for
        // the aperture radius R and focal length f; then from metres of sensor to pixels.
        const auto radius{ lens.mApertureRadius * lens.mFocalLength / ( lens.mFocusDistance - lens.mFocalLength ) };
        const auto infinity{ radius * width / ( settings.mSensorWidth * kMetersPerMillimeter ) };

        // GetBlur solved for the distance.
        const auto sharp{ kSharpRadius / infinity };

        return FocusReading{
            .mIsActive = settings.mEnabled && settings.mMaxBlurPercent > 0.0f,
            .mDistance = lens.mFocusDistance,
            .mBlurAtInfinity = infinity,
            .mLargestBlur = settings.mMaxBlurPercent * kPercent * width,
            .mNearestSharp = lens.mFocusDistance / ( 1.0f + sharp ),
            .mFarthestSharp = sharp < 1.0f ? lens.mFocusDistance / ( 1.0f - sharp ) : std::numeric_limits<core::f32>::infinity(),
        };
    }

    // =================================================
    // Focus
    // =================================================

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

    // =================================================
    // The light meter
    // =================================================

    static constexpr f32 kMiddleGrey{ 0.18f };
    static constexpr f32 kDarkest{ 1.0e-12f };

    // One color per stop, the first for everything darker, the last for everything brighter.
    static constexpr i32 kFirstStop{ -6 };
    static constexpr float3 kStopColors[]{
        { 0.02f, 0.00f, 0.05f },
        { 0.10f, 0.00f, 0.30f },
        { 0.00f, 0.03f, 0.60f },
        { 0.00f, 0.25f, 0.60f },
        { 0.03f, 0.05f, 0.06f },
        { 0.10f, 0.10f, 0.10f },
        { 0.03f, 0.40f, 0.05f },
        { 0.60f, 0.25f, 0.28f },
        { 0.45f, 0.45f, 0.45f },
        { 0.90f, 0.80f, 0.05f },
        { 1.00f, 0.30f, 0.00f },
        { 1.00f, 0.00f, 0.00f },
    };

    auto GetEvOfLuminance( const f32 nits ) -> f32 {
        // Exposed for EV 0, middle grey is this bright.
        const auto grey{ kMiddleGrey / ( scene::GetExposureScale( 0.0f, 0.0f ) * kPhotometricScale ) };
        return std::log2( glm::max( nits, kDarkest ) / grey );
    }

    auto GetStopsOverMiddleGrey( const f32 nits, const f32 exposure ) -> f32 {
        return std::log2( glm::max( nits * kPhotometricScale * exposure, kDarkest ) / kMiddleGrey );
    }

    auto GetExposureColor( const f32 stops ) -> float3 {
        const auto index{ static_cast<i32>( std::floor( stops + 0.5f ) ) - kFirstStop };
        return kStopColors[glm::clamp( index, 0, static_cast<i32>( std::size( kStopColors ) ) - 1 )];
    }

}// namespace mikoto::graphics
