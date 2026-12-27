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

#ifndef MIKOTO_RENDERER_CORE_LIGHT_METER_HH
#define MIKOTO_RENDERER_CORE_LIGHT_METER_HH

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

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

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_LIGHT_METER_HH
