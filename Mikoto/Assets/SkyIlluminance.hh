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

#ifndef MIKOTO_ASSETS_SKY_ILLUMINANCE_HH
#define MIKOTO_ASSETS_SKY_ILLUMINANCE_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/Image.hh>

namespace mikoto::asset {

    /**
     * How much light a picture of the surroundings throws on level ground, in the picture's own units:
     * the integral of its upper half, weighted by the cosine to the zenith.
     * @param panorama An equirectangular picture whose first row is the zenith.
     * @returns Nothing when its pixels can't be read.
     */
    MKT_NODISCARD auto MeasureSkyIlluminance( const Image &panorama ) -> eastl::optional<core::f32>;

    /**
     * The same for a cube.
     * @param top The face overhead.
     * @param sides The four faces around it, their first rows at the top.
     */
    MKT_NODISCARD auto MeasureSkyIlluminance( const Image &top, eastl::span<const ImageHandle> sides ) -> eastl::optional<core::f32>;

    /**
     * Where a picture of the surroundings is brightest above the horizon: at its sun, if it shows one.
     * @param panorama As for MeasureSkyIlluminance.
     * @returns The direction to it in the world, as the sky is drawn. Nothing when the pixels can't be read.
     */
    MKT_NODISCARD auto FindSkySun( const Image &panorama ) -> eastl::optional<core::float3>;

    /**
     * The same for a cube.
     * @param sides The faces at +X, -X, +Z and -Z, in this order: right, left, back and front.
     */
    MKT_NODISCARD auto FindSkySun( const Image &top, eastl::span<const ImageHandle> sides ) -> eastl::optional<core::float3>;

}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_SKY_ILLUMINANCE_HH
