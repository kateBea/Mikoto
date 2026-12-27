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

#ifndef MIKOTO_MATH_COLOR_TEMPERATURE_HH
#define MIKOTO_MATH_COLOR_TEMPERATURE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::math {

    /** The temperatures the functions below know, in kelvin: from a dying ember to a deep blue sky. */
    inline constexpr core::f32 kLowestColorTemperature{ 1667.0f };
    inline constexpr core::f32 kHighestColorTemperature{ 20'000.0f };

    /**
     * The color of a body that glows at this temperature: a candle has 1,900 K, a bulb 2,700, daylight 6,500.
     * @returns Linear Rec. 709, its largest channel at 1.
     */
    MKT_NODISCARD auto GetTemperatureColor( core::f32 kelvin ) -> core::float3;

    /** The temperature whose color comes closest to a linear Rec. 709 color. */
    MKT_NODISCARD auto FindColorTemperature( const core::float3 &color ) -> core::f32;

}// namespace mikoto::math

#endif// MIKOTO_MATH_COLOR_TEMPERATURE_HH
