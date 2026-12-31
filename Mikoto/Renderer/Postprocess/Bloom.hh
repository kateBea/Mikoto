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

#ifndef MIKOTO_RENDERER_POSTPROCESS_BLOOM_HH
#define MIKOTO_RENDERER_POSTPROCESS_BLOOM_HH

#include <cmath>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    /** Where the light around bright things comes from. */
    enum class BloomMethod : core::u32 {
        eLens, /**< Every pixel gives a small part of its light to its surroundings, as in a lens. */
        eGlow, /**< Light is added around what is brighter than a threshold. A style. */
        eCount,
    };

    /** How the light spreads around bright things. */
    struct BloomLook {
        BloomMethod mMethod{ BloomMethod::eLens };

        core::f32 mSpread{ 0.04f }; /**< Lens: the part of its light that a pixel gives away. */

        core::f32 mThreshold{}; /**< Glow: stops over white in the exposed picture. */
        core::f32 mIntensity{ 0.25f };

        core::f32 mScatter{ 0.85f };
        core::f32 mRadius{ 1.0f };
    };

    /** A look, and whether there is bloom at all. */
    struct BloomSettings : BloomLook {
        bool mEnabled{ true };
    };

    /** How much of the spread light the picture gets; zero without bloom. */
    MKT_NODISCARD constexpr auto GetBloomStrength( const BloomSettings &settings ) -> core::f32 {
        if ( !settings.mEnabled ) {
            return 0.0f;
        }

        return settings.mMethod == BloomMethod::eLens ? settings.mSpread : settings.mIntensity;
    }

    /** What the picture keeps of its own light: a lens only moves it. */
    MKT_NODISCARD constexpr auto GetBloomRemainder( const BloomSettings &settings ) -> core::f32 {
        return settings.mMethod == BloomMethod::eLens ? 1.0f - GetBloomStrength( settings ) : 1.0f;
    }

    /** The light a pixel needs before it glows, in the renderer's units, under this exposure. */
    MKT_NODISCARD inline auto GetBloomThreshold( const BloomLook &settings, const core::f32 exposure ) -> core::f32 {
        return settings.mMethod == BloomMethod::eLens ? 0.0f : std::exp2( settings.mThreshold ) / exposure;
    }

    /** Brighter light than this many times white spreads as if it were this bright: the sun must not cover the picture. */
    inline constexpr core::f32 kBrightestBloom{ 64.0f };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_POSTPROCESS_BLOOM_HH
