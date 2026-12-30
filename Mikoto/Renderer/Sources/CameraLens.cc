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
#include <limits>

#include <glm/glm.hpp>

#include <Renderer/Core/CameraLens.hh>

namespace mikoto::renderer {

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

}// namespace mikoto::renderer
