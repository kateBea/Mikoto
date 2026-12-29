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

#ifndef MIKOTO_MATERIAL_COLOR_GRADIENT_HH
#define MIKOTO_MATERIAL_COLOR_GRADIENT_HH

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

namespace mikoto::material {

    inline constexpr core::u32 kColorGradientStops{ 8 };

    /** What a gradient runs along. */
    enum class ColorGradientSource : core::u32 {
        eUvU,
        eUvV,
        eWorldX,
        eWorldY,
        eWorldZ,
        eParticleLifetime,
        eDensity,
        eDepth,
        eLuminance,
    };

    /**
     * Structured-buffer ABI shared with ColorGradient_Helpers.slang. Stop colors
     * are linear RGBA. Range maps source units to [0,1]; Z is blend strength.
     */
    struct ColorGradientSettings {
        eastl::array<core::float4, kColorGradientStops> mColors{
            core::float4{ 0.0f, 0.0f, 0.0f, 1.0f }, core::float4{ 1.0f } };
        eastl::array<core::float4, kColorGradientStops / 4> mPositions{ core::float4{ 0.0f, 1.0f, 1.0f, 1.0f }, core::float4{ 1.0f } };
        core::float4 mRange{ 0.0f, 1.0f, 1.0f, 0.0f };
        /** Enabled, ColorGradientSource, number of stops, repeat instead of clamp. */
        core::uint4 mOptions{ 0u, 0u, 2u, 0u };

        MKT_NODISCARD auto operator==( const ColorGradientSettings & ) const -> bool = default;
    };

    auto SanitizeColorGradient( ColorGradientSettings &settings ) -> void;
    MKT_NODISCARD auto EvaluateColorGradient( const ColorGradientSettings &settings, core::f32 coordinate ) -> core::float4;
    MKT_NODISCARD auto SerializeColorGradient( const ColorGradientSettings &settings ) -> yaml::Node;
    MKT_NODISCARD auto DeserializeColorGradient( const yaml::Node &node, ColorGradientSettings defaults = {} ) -> ColorGradientSettings;

}// namespace mikoto::material

#endif// MIKOTO_MATERIAL_COLOR_GRADIENT_HH
