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

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <Graphics/Modules/PostProcessing/EffectSettings.hh>

namespace mikoto::graphics {

    auto GetLensDistortionParameters( const material::LensDistortionSettings &settings,
        core::f32 aspectRatio ) -> LensDistortionParameters {
        LensDistortionParameters parameters{};
        if ( !settings.mEnabled ) {
            return parameters;
        }

        parameters.mTangentialCenter = core::float4{ settings.mTangential, settings.mCenter };
        if ( settings.mUseCalibration ) {
            parameters.mCoefficients = core::float4{ settings.mRadial, 1.0f };
            parameters.mScale = core::float4{ settings.mFocalScale, settings.mScale, 1.0f };
            return parameters;
        }

        // Direct radial UV mapping, as used by ycw/three-lens-distortion and pmndrs:
        // https://github.com/ycw/three-lens-distortion/blob/main/src/LensDistortionShader.js
        // Normalize the furthest viewport corner to radius one, including aspect
        // and zoom-out. |k| <= 0.3 keeps the cubic's radial derivative >= 0.1,
        // avoiding folds over the complete artistic slider range.
        constexpr core::f32 kMaximumArtisticCoefficient{ 0.3f };
        const core::float2 coefficients{ -settings.mIntensity * kMaximumArtisticCoefficient * settings.mAxisMultiplier };
        const core::float2 aspect{ aspectRatio, 1.0f };
        const auto furthestCorner{ glm::max( settings.mCenter, core::float2{ 1.0f } - settings.mCenter ) * aspect };
        const auto radiusScale{ glm::min( settings.mAutoCrop ? 1.0f : settings.mScale, 1.0f ) / glm::length( furthestCorner ) };
        auto zoom{ settings.mScale };
        if ( settings.mAutoCrop ) {
            const auto maximumExpansion{ glm::max( coefficients.x, coefficients.y ) };
            auto crop{ 1.0f + glm::max( maximumExpansion, 0.0f ) };
            // With r <= 1, (1 + k / crop^2) / crop <= 1 fits every UV into
            // the source. Solve crop^3 - crop^2 - k = 0 once on the CPU;
            // starting above the root makes each step conservative.
            constexpr core::u32 kCropIterations{ 4 };
            for ( core::u32 iteration{}; iteration < kCropIterations; ++iteration ) {
                const auto square{ crop * crop };
                crop -= ( square * crop - square - glm::max( maximumExpansion, 0.0f ) ) /
                    ( 3.0f * square - 2.0f * crop );
            }
            constexpr core::f32 kCropRoundingMargin{ 0.00001f };
            zoom = glm::max( zoom, 1.0f ) * ( crop + ( maximumExpansion > 0.0f ? kCropRoundingMargin : 0.0f ) );
        }

        parameters.mCoefficients = core::float4{ coefficients, 0.0f, 1.0f };
        parameters.mScale = core::float4{ aspect * radiusScale, zoom, 0.0f };
        return parameters;
    }

}// namespace mikoto::graphics
