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

#ifndef MIKOTO_RENDERER_CORE_CAMERA_LENS_HH
#define MIKOTO_RENDERER_CORE_CAMERA_LENS_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Camera.hh>

namespace mikoto::renderer {

    /** A camera's thin lens in metres and radians, as raster depth of field and the path tracer read it. */
    struct CameraLens {
        core::f32 mFocalLength{};
        core::f32 mFocusDistance{};
        core::f32 mApertureRadius{};

        /** The diaphragm's opening ( base/Aperture.slang ). mBladeCurvature: 0 straight, 1 a circle. */
        core::f32 mBladeCount{};
        core::f32 mBladeCurvature{};
        core::f32 mBladeRotation{};
    };

    MKT_NODISCARD auto GetCameraLens( const scene::DepthOfFieldSettings &settings, core::f32 focusDistance ) -> CameraLens;

    /** How far a view is blurred: distances in meters along the view, blur in pixels of the picture's width. */
    struct FocusReading {
        bool mIsActive{}; /**< false where the camera or the quality blurs nothing */

        core::f32 mDistance{};
        core::f32 mBlurAtInfinity{}; /**< the radius there, before the limit */
        core::f32 mLargestBlur{};    /**< the limit */

        // What is sharper than a pixel; the farthest may be infinite.
        core::f32 mNearestSharp{};
        core::f32 mFarthestSharp{};

        /** The blur's radius at a distance: negative before the focus, positive behind it. */
        MKT_NODISCARD auto GetBlur( core::f32 distance ) const -> core::f32;
    };

    /** @param width The picture's, in pixels. */
    MKT_NODISCARD auto GetFocusReading( const scene::DepthOfFieldSettings &settings, core::f32 focusDistance, core::f32 width ) -> FocusReading;

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_CAMERA_LENS_HH
