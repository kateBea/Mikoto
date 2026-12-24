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

#ifndef MIKOTO_RENDERER_CORE_IES_PROFILE_HH
#define MIKOTO_RENDERER_CORE_IES_PROFILE_HH

#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>

/**
 * IES photometric profiles ( ANSI/IES LM-63, the 1986 to 2019 revisions ): how a luminaire's luminous
 * intensity varies with direction. A point or spot light with a profile keeps its lumens; the profile
 * only redistributes them.
 *
 * The file's candela table is resampled onto a fixed grid over the vertical angle θ ( 0 at nadir, the
 * light's down axis, to 180° at zenith ) and the horizontal angle φ ( 0 along the light's x axis,
 * turning towards its z axis, around the full circle ), and normalized so its mean over the sphere is
 * one:
 *
 *   I'( θ, φ ) = I( θ, φ ) × 4π / ∫ I dω,   ∫ I dω = Σ I sin θ Δθ Δφ
 *
 * so multiplying a light's intensity Φ / 4π by I' gives the luminaire's shape at the light's power.
 * Only type C photometry ( the vertical axis is the lamp's, as for almost every architectural fixture )
 * is read. Horizontal symmetries the format allows ( one plane, a quadrant, a half ) are unfolded.
 * https://www.ies.org/standards/standards-under-development/lm-63-19/
 */
namespace mikoto::renderer {

    /** The resampled grid: φ along the rows ( texture x ), θ down the columns ( texture y ). */
    inline constexpr core::u32 kIesHorizontalSamples{ 64 };
    inline constexpr core::u32 kIesVerticalSamples{ 64 };
    inline constexpr core::u32 kIesSampleCount{ kIesHorizontalSamples * kIesVerticalSamples };

    /** How a lamp spreads its light, read from an IES file. */
    struct IesProfile {
        eastl::vector<core::f32> mValues{}; /**< kIesSampleCount, row by row ( θ ), sphere mean 1 */
    };

    /** @throws RuntimeException When the text is not an LM-63 file with type C photometry. */
    MKT_NODISCARD auto ParseIesProfile( eastl::string_view text ) -> IesProfile;

    /** @throws RuntimeException When the file cannot be read or parsed. */
    MKT_NODISCARD auto LoadIesProfile( const filesystem::Path &path ) -> IesProfile;

    /** An R32F texture of the profile for raster lighting ( kIesHorizontalSamples × kIesVerticalSamples ). */
    MKT_NODISCARD auto CreateIesProfileTexture( rhi::IGpuDevice &device, const IesProfile &profile ) -> rhi::TextureHandle;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_IES_PROFILE_HH
