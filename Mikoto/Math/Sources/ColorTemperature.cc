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

#include <limits>

#include <glm/glm.hpp>

#include <Math/ColorTemperature.hh>

namespace mikoto::math {
    using namespace mikoto::core;

    // Temperatures look evenly spaced in their reciprocal, so that is what the search walks along.
    static constexpr u32 kSearchSteps{ 256 };

    auto GetTemperatureColor( const f32 kelvin ) -> float3 {
        // B. Kang and others, "Design of Advanced Color Temperature Control System for HDTV Applications",
        // 2002: cubic curves for the chromaticity of a black body.
        const auto temperature{ glm::clamp( kelvin, kLowestColorTemperature, kHighestColorTemperature ) };
        const auto t{ 1000.0f / temperature };
        const auto x{ temperature <= 4000.0f ? ( ( -0.2661239f * t - 0.2343589f ) * t + 0.8776956f ) * t + 0.179910f
                                             : ( ( -3.0258469f * t + 2.1070379f ) * t + 0.2226347f ) * t + 0.240390f };
        f32 y{};

        if ( temperature <= 2222.0f ) {
            y = ( ( -1.1063814f * x - 1.34811020f ) * x + 2.18555832f ) * x - 0.20219683f;
        } else if ( temperature <= 4000.0f ) {
            y = ( ( -0.9549476f * x - 1.37418593f ) * x + 2.09137015f ) * x - 0.16748867f;
        } else {
            y = ( ( 3.0817580f * x - 5.87338670f ) * x + 3.75112997f ) * x - 0.37001483f;
        }

        const float3 xyz{ x / y, 1.0f, ( 1.0f - x - y ) / y };
        const float3 rgb{
            3.2404542f * xyz.x - 1.5371385f * xyz.y - 0.4985314f * xyz.z,
            -0.9692660f * xyz.x + 1.8760108f * xyz.y + 0.0415560f * xyz.z,
            0.0556434f * xyz.x - 0.2040259f * xyz.y + 1.0572252f * xyz.z,
        };

        const auto positive{ glm::max( rgb, 0.0f ) };
        return positive / glm::max( positive.x, glm::max( positive.y, positive.z ) );
    }

    auto FindColorTemperature( const float3 &color ) -> f32 {
        static constexpr f32 kDaylight{ 6500.0f };
        const auto largest{ glm::max( color.x, glm::max( color.y, color.z ) ) };

        if ( largest <= 0.0f ) {
            return kDaylight;
        }

        const auto wanted{ color / largest };
        f32 closest{ kDaylight };
        f32 smallest{ std::numeric_limits<f32>::max() };

        for ( u32 step{}; step <= kSearchSteps; ++step ) {
            const auto share{ static_cast<f32>( step ) / static_cast<f32>( kSearchSteps ) };
            const auto kelvin{ 1.0f / glm::mix( 1.0f / kLowestColorTemperature, 1.0f / kHighestColorTemperature, share ) };
            const auto difference{ GetTemperatureColor( kelvin ) - wanted };

            if ( const auto distance{ glm::dot( difference, difference ) }; distance < smallest ) {
                smallest = distance;
                closest = kelvin;
            }
        }

        return closest;
    }
}// namespace mikoto::math
