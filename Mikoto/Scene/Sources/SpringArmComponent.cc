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

#include <Scene/Components/SpringArmComponent.hh>

namespace mikoto::scene {

    // Times below this count as instant; field of view within these bounds.
    static constexpr core::f32 kMinBlendTime{ 0.0f };
    static constexpr core::f32 kMaxFieldOfView{ 170.0f };

    auto SpringArmComponent::Orbit( const core::float2 &mouseDelta ) -> void {
        // Mouse right turns the view right ( yaw decreases ); mouse down looks down.
        mYaw = glm::mod( mYaw - mouseDelta.x * kOrbitDegreesPerPixel * mRotationSpeed + 180.0f, 360.0f ) - 180.0f;
        mPitch = glm::clamp( mPitch - mouseDelta.y * kOrbitDegreesPerPixel * mRotationSpeed, mMinPitch, mMaxPitch );
    }

    auto SpringArmComponent::Zoom( core::f32 notches ) -> void {
        mArmLength = glm::clamp( mArmLength - notches * kZoomMetresPerNotch * mZoomSensitivity, mMinArmLength, mMaxArmLength );
    }

    auto SpringArmComponent::Sanitize() -> void {
        mMinArmLength = glm::max( mMinArmLength, kSpringArmMinLength );
        mMaxArmLength = glm::max( mMaxArmLength, mMinArmLength );
        mArmLength = glm::clamp( mArmLength, mMinArmLength, mMaxArmLength );
        mAimArmLength = glm::max( mAimArmLength, kSpringArmMinLength );

        mMinPitch = glm::clamp( mMinPitch, -kSpringArmPitchLimit, kSpringArmPitchLimit );
        mMaxPitch = glm::clamp( mMaxPitch, mMinPitch, kSpringArmPitchLimit );
        mPitch = glm::clamp( mPitch, mMinPitch, mMaxPitch );
        mRoll = glm::clamp( mRoll, -kSpringArmRollLimit, kSpringArmRollLimit );

        mRotationSpeed = glm::max( mRotationSpeed, 0.0f );
        mZoomSensitivity = glm::max( mZoomSensitivity, 0.0f );
        mShoulderSwapTime = glm::max( mShoulderSwapTime, kMinBlendTime );
        mAimBlendTime = glm::max( mAimBlendTime, kMinBlendTime );
        mProbeRadius = glm::max( mProbeRadius, 0.0f );
        mFollowSpeed = glm::max( mFollowSpeed, 0.0f );
        mFieldOfView = glm::clamp( mFieldOfView, 0.0f, kMaxFieldOfView );
        mAimFieldOfView = glm::clamp( mAimFieldOfView, 1.0f, kMaxFieldOfView );
    }
}// namespace mikoto::scene
