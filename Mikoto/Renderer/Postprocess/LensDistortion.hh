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

#ifndef MIKOTO_RENDERER_POSTPROCESS_LENS_DISTORTION_HH
#define MIKOTO_RENDERER_POSTPROCESS_LENS_DISTORTION_HH

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Material/PostProcessSettings.hh>

namespace mikoto::renderer {

    /** Sampling parameters mirrored by LensDistortion_Helpers.slang. */
    struct LensDistortionParameters {
        core::float4 mCoefficients{}; /**< Artistic kx/ky/unused, or calibrated k1/k2/k3; w enables. */
        core::float4 mTangentialCenter{ 0.0f, 0.0f, 0.5f, 0.5f }; /**< p1/p2, UV center. */
        core::float4 mScale{ 1.0f, 1.0f, 1.0f, 0.0f }; /**< Radius metric or focal scale, zoom, calibration flag. */
    };

    /** Prepares aspect-correct artistic mapping/crop or the authored calibration.
     * aspectRatio is the sampled image width / height. No GPU work or allocations.
     */
    MKT_NODISCARD auto GetLensDistortionParameters( const material::LensDistortionSettings &settings,
        core::f32 aspectRatio ) -> LensDistortionParameters;

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_POSTPROCESS_LENS_DISTORTION_HH
