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

#ifndef MIKOTO_RENDERER_POSTPROCESS_GTAO_HH
#define MIKOTO_RENDERER_POSTPROCESS_GTAO_HH

#include <Core/Types.hh>

namespace mikoto::renderer {

    /**
     * XeGTAO's tuned defaults; radius is in view/world units, not pixels.
     * https://github.com/GameTechDev/XeGTAO/blob/a5b1686c7ea37788eeb3576b5be47f7c03db532c/Source/Rendering/Shaders/XeGTAO.h
     */
    struct GtaoSettings {
        static constexpr core::u32 kMaxSlices{ 8 };
        static constexpr core::u32 kMaxStepsPerSlice{ 8 };
        static constexpr core::u32 kMaxDenoisePasses{ 3 };

        // Quality.
        core::u32 mSlices{ 3 };
        core::u32 mStepsPerSlice{ 3 };
        core::u32 mDenoisePasses{ 1 };

        core::f32 mRadius{ 0.5f };
        core::f32 mIntensity{ 1.0f };

        // Tuning, with the defaults of Intel's XeGTAO.
        core::f32 mRadiusMultiplier{ 1.457f };
        core::f32 mFalloffRange{ 0.615f };
        core::f32 mSampleDistributionPower{ 2.0f };
        core::f32 mThinOccluderCompensation{};
        core::f32 mFinalValuePower{ 2.2f };
        core::f32 mDepthMipOffset{ 3.3f };

        core::f32 mDenoiseStrength{ 1.0f };

        auto operator==( const GtaoSettings &other ) const -> bool = default;
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_POSTPROCESS_GTAO_HH
