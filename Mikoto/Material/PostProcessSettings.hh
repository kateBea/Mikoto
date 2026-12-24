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

#ifndef MIKOTO_MATERIAL_POST_PROCESS_SETTINGS_HH
#define MIKOTO_MATERIAL_POST_PROCESS_SETTINGS_HH

#include <EASTL/array.h>
#include <yaml-cpp/yaml.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::material {

    /** Corrections before tone mapping: exposure, white balance and the balance of the channels. */
    struct ColorCorrectionSettings {
        bool mEnabled{};

        core::f32 mExposure{}; /**< Stops. */
        core::f32 mTemperature{}; /**< Normalized blue/yellow, [-1,1]. */
        core::f32 mTint{}; /**< Normalized green/magenta, [-1,1]. */

        /** Channel mixer: each output channel from red, green and blue. */
        core::float3 mRed{ 1.0f, 0.0f, 0.0f };
        core::float3 mGreen{ 0.0f, 1.0f, 0.0f };
        core::float3 mBlue{ 0.0f, 0.0f, 1.0f };
    };

    /** The look: slope, offset and power, and shadows, midtones and highlights apart. */
    struct ColorGradingSettings {
        bool mEnabled{};

        // Slope, offset and power, as an ASC CDL.
        core::float3 mSlope{ 1.0f };
        core::float3 mOffset{};
        core::float3 mPower{ 1.0f };

        // Wheels, and the luminance ranges they reach.
        core::float3 mShadows{ 1.0f };
        core::float3 mMidtones{ 1.0f };
        core::float3 mHighlights{ 1.0f };
        core::float4 mRanges{ 0.0f, 0.333f, 0.55f, 1.0f };

        core::f32 mContrast{ 1.0f };
        core::f32 mVibrance{ 1.0f };
        core::f32 mSaturation{ 1.0f };
    };

    /** Grain made of simulated film crystals. */
    struct FilmGrainSettings {
        core::f32 mAmount{ 0.01f };

        // Grain size.
        core::f32 mRadius{ 0.35f }; /**< Mean grain radius in output pixels. */
        core::f32 mRadiusVariation{ 0.1f }; /**< Standard deviation / mean. */

        // Reconstruction.
        core::f32 mFilterSigma{ 0.6f }; /**< Gaussian reconstruction width, pixels. */
        core::f32 mChromaticity{}; /**< 0: common RGB emulsion, 1: independent layers. */

        core::f32 mFrameRate{ 24.0f }; /**< 0 freezes the pattern. */

        core::u32 mSamples{ 8 }; /**< Monte Carlo reconstruction samples. */
        core::u32 mSeed{ 1 };
    };

    /** How a lens bends the picture, by an intensity or by the values of a calibration. */
    struct LensDistortionSettings {
        bool mEnabled{};
        bool mUseCalibration{}; /**< Selects the Brown-Conrady model; preserves both setups. */
        bool mAutoCrop{ true }; /**< Artistic model: remove uncovered borders. */

        // Artistic model.
        core::f32 mIntensity{};// [-1,1]: barrel / pincushion.
        core::float2 mAxisMultiplier{ 1.0f }; /**< Independent horizontal/vertical strength. */

        // Calibrated model.
        core::float3 mRadial{}; /**< Brown-Conrady k1, k2, k3. */
        core::float2 mTangential{}; /**< p1, p2. */

        // Shared by both.
        core::float2 mCenter{ 0.5f };
        core::float2 mFocalScale{ 1.0f }; /**< Normalized camera intrinsics. */
        core::f32 mScale{ 1.0f }; /**< Crop/overscan scale. */
    };

    auto SanitizeColorCorrection( ColorCorrectionSettings &settings ) -> void;
    auto SanitizeColorGrading( ColorGradingSettings &settings ) -> void;
    auto SanitizeFilmGrain( FilmGrainSettings &settings ) -> void;
    auto SanitizeLensDistortion( LensDistortionSettings &settings ) -> void;

    MKT_NODISCARD auto SerializeColorCorrection( const ColorCorrectionSettings &settings ) -> YAML::Node;
    MKT_NODISCARD auto SerializeColorGrading( const ColorGradingSettings &settings ) -> YAML::Node;
    MKT_NODISCARD auto SerializeFilmGrain( const FilmGrainSettings &settings ) -> YAML::Node;
    MKT_NODISCARD auto SerializeLensDistortion( const LensDistortionSettings &settings ) -> YAML::Node;

    MKT_NODISCARD auto DeserializeColorCorrection( const YAML::Node &node ) -> ColorCorrectionSettings;
    MKT_NODISCARD auto DeserializeColorGrading( const YAML::Node &node ) -> ColorGradingSettings;
    MKT_NODISCARD auto DeserializeFilmGrain( const YAML::Node &node ) -> FilmGrainSettings;
    MKT_NODISCARD auto DeserializeLensDistortion( const YAML::Node &node ) -> LensDistortionSettings;

}// namespace mikoto::material

#endif// MIKOTO_MATERIAL_POST_PROCESS_SETTINGS_HH
