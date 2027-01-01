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

#ifndef MIKOTO_GRAPHICS_CAMERA_LENS_HH
#define MIKOTO_GRAPHICS_CAMERA_LENS_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Camera.hh>

namespace mikoto::scene {
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    // =================================================
    // The lens
    // =================================================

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

    // =================================================
    // Focus
    // =================================================

    /**
     * How far in front of a camera the actor it focuses on is, along the view axis, in meters.
     * Nothing without such an actor or joint, or when it is behind the camera.
     */
    MKT_NODISCARD auto GetActorFocusDistance( const scene::World &world, const scene::Camera &camera ) -> eastl::optional<core::f32>;

    /**
     * One view's focus distance ( scene::CameraFocus ): what the camera asks for, reached the way a
     * lens reaches it. The change is even in 1 / distance, so near and far pulls look alike.
     */
    class CameraFocusTracker final {
    public:
        /**
         * Moves on to this frame.
         * @param world Holds the actor in focus; may be null.
         * @param camera The view's camera; null forgets the focus.
         * @param measured What the view shows at the camera's focus point ( FocusMeterModule ), in
         * meters; nothing where that is the sky.
         * @param time Seconds, on any clock that only goes forward.
         */
        auto Update( const scene::World *world, const scene::Camera *camera, eastl::optional<core::f32> measured, core::f64 time ) -> void;

        /** The distance in focus now, in meters. */
        MKT_NODISCARD auto GetDistance() const -> core::f32;

    private:
        // [Internal usage]
        MKT_NODISCARD static auto FindDistance( const scene::World *world, const scene::Camera &camera, eastl::optional<core::f32> measured ) -> eastl::optional<core::f32>;

    private:
        const scene::Camera *mCamera{};
        scene::CameraFocusMode mMode{};

        core::f32 mDistance{ scene::DepthOfFieldSettings{}.mFocusDistance };
        core::f32 mTarget{ scene::DepthOfFieldSettings{}.mFocusDistance };
        core::f32 mWait{}; /**< seconds a new distance has lasted */
        core::f64 mTime{};
        bool mHasTarget{};
    };

    // =================================================
    // The light meter
    // =================================================

    /** The brightnesses the light meter counts pixels at, a quarter of a stop each. Matches LightMeter_Comp.slang. */
    inline constexpr core::usize kLightMeterBins{ 96 };
    inline constexpr core::f32 kLightMeterFirstEv{ -6.0f };
    inline constexpr core::f32 kLightMeterBinStops{ 0.25f };

    /** What the light meter saw at its point, and in the whole picture. */
    struct LightMeterReading {
        core::f32 mNits{}; /**< The light that comes to the camera from the point. */
        core::f32 mLux{};  /**< The light that falls on the surface there, if it is matte; zero when unknown. */
        core::f32 mExposure{ 1.0f }; /**< What the renderer's light is multiplied by on this view. */

        eastl::array<core::u32, kLightMeterBins> mHistogram{};
    };

    /** The EV100 at which light of this luminance comes out as middle grey. */
    MKT_NODISCARD auto GetEvOfLuminance( core::f32 nits ) -> core::f32;

    /** How many stops above middle grey light of this luminance looks. */
    MKT_NODISCARD auto GetStopsOverMiddleGrey( core::f32 nits, core::f32 exposure ) -> core::f32;

    /**
     * The color that the view "Exposure in false colors" gives to a brightness.
     * @param stops Stops above middle grey.
     * @returns Linear RGB. Matches base/ExposureColors.slang.
     */
    MKT_NODISCARD auto GetExposureColor( core::f32 stops ) -> core::float3;

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_CAMERA_LENS_HH
