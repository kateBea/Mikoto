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

#ifndef MIKOTO_SCENE_EXPOSURE_HH
#define MIKOTO_SCENE_EXPOSURE_HH

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

namespace mikoto::scene {

    /** Where a view's exposure comes from. */
    enum class ExposureMode : core::u32 {
        eAutomatic, /**< Measured from the picture. */
        eManual,    /**< A fixed EV100. */
        eCamera,    /**< From aperture, shutter and ISO. */
        eCount,
    };

    /** Which post-process volumes may give an automatic view other settings. */
    enum class ExposureScope : core::u32 {
        eLocalZone,          /**< One volume; outside it the exposure is the manual one. */
        eGlobalLevel,        /**< Those without bounds. */
        eOverlappingVolumes, /**< Any the camera is in. */
        eCount,
    };

    /** The scene brightnesses the night and day curve has a value at: EV -4, 0, 4, 8, 12 and 16. */
    inline constexpr core::usize kNightAndDayPoints{ 6 };
    inline constexpr core::f32 kNightAndDayFirstEv{ -4.0f };
    inline constexpr core::f32 kNightAndDayEvStep{ 4.0f };

    /**
     * How bright a view is, in EV100 throughout: a sunny day is 15, an office 8, a street at night 3.
     * Zero compensation is the neutral picture in every mode.
     */
    struct ExposureSettings {
        ExposureMode mMode{ ExposureMode::eAutomatic };
        core::f32 mCompensation{}; /**< Stops; positive values brighten the picture. */

        core::f32 mManualEv{ 15.0f };

        // Camera, with the lens' aperture.
        core::f32 mShutterSeconds{ 1.0f / 125.0f };
        core::f32 mIso{ 100.0f };

        // Automatic: the brightnesses it adapts to, and how fast.
        core::f32 mMinimumEv{ -2.0f };
        core::f32 mMaximumEv{ 16.0f };
        core::f32 mSpeedUp{ 3.0f }; /**< Toward brighter scenes, inverse seconds. */
        core::f32 mSpeedDown{ 1.0f };

        /** Stops by the scene's brightness, so a night stays dark and snow stays white. */
        eastl::array<core::f32, kNightAndDayPoints> mNightAndDay{ -3.0f, -1.8f, -0.8f, -0.2f, 0.0f, 0.4f };

        // Which part of the picture is measured. The brighter part: a dark doorway must not burn out the street.
        core::f32 mLowPercentile{ 0.4f };
        core::f32 mHighPercentile{ 0.95f };
        core::f32 mPerceivedLightness{}; /**< 0 meters luminance, 1 how bright colours look ( base/Lightness.slang ). */
        bool mCenterWeighted{};

        // Local: how far dark and bright parts of the picture come toward its middle, in every mode. Their
        // detail stays. 0 is off, 1 leaves nothing but detail.
        core::f32 mLocalShadows{};
        core::f32 mLocalHighlights{};

        ExposureScope mScope{ ExposureScope::eGlobalLevel };
        core::u64 mVolumeEntityID{}; /**< For ExposureScope::eLocalZone. */
    };

    auto SanitizeExposure( ExposureSettings &settings ) -> void;

    MKT_NODISCARD auto SerializeExposure( const ExposureSettings &settings ) -> yaml::Node;
    MKT_NODISCARD auto DeserializeExposure( const yaml::Node &node ) -> ExposureSettings;

    /** The EV100 a real camera with these settings is right for. */
    MKT_NODISCARD auto GetCameraEv( const ExposureSettings &settings, core::f32 aperture ) -> core::f32;

    /** The darkest scene, in EV100, that a view with these settings shows as a normal picture. */
    MKT_NODISCARD auto GetDarkestEv( const ExposureSettings &settings, core::f32 aperture ) -> core::f32;

    /**
     * What the renderer's light is multiplied by before tone mapping, for an EV100 and a
     * compensation in stops. Metal, paper and skin in that light come out as a photograph shows them.
     */
    MKT_NODISCARD auto GetExposureScale( core::f32 ev, core::f32 compensation ) -> core::f32;

    /** The same for a view that isn't measured; an automatic one takes its manual EV. */
    MKT_NODISCARD auto GetExposureScale( const ExposureSettings &settings, core::f32 aperture ) -> core::f32;

    /**
     * A fixed exposure for previews and tools, which light things with values around 1.
     * @param brightness One is the neutral picture, two is twice the light.
     */
    MKT_NODISCARD auto MakePreviewExposure( core::f32 brightness = 1.0f ) -> ExposureSettings;

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_EXPOSURE_HH
