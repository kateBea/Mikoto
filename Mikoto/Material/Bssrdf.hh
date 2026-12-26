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

#ifndef MIKOTO_MATERIAL_BSSRDF_HH
#define MIKOTO_MATERIAL_BSSRDF_HH

#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::material {

    /**
     * PBRT photon-beam diffusion, evaluated at the material's exact RGB albedos.
     * Each float4 holds optical radius followed by the three radial profile values.
     * CDFs integrate a nonnegative piecewise-linear profile, shared with the GPU sampler.
     */
    inline constexpr core::u32 kBssrdfRadiusSamples{ 64 };

    /** How far light travels under a surface, for red, green and blue, as a table the path tracer samples. */
    struct BssrdfProfile {
        eastl::array<core::float4, kBssrdfRadiusSamples> mProfile{};
        eastl::array<core::float4, kBssrdfRadiusSamples> mCDF{};
    };

    /**
     * The single-scattering albedo rho whose effective ( multiple-scattering ) albedo is the given
     * colour, per channel: OpenPBR's subsurface_color is the colour the surface shows, PBRT's
     * SubsurfaceFromDiffuse inversion.
     * @param g The phase function's anisotropy ( subsurface_scatter_anisotropy ).
     * @param eta The interface's relative index ( specular_ior ).
     */
    MKT_NODISCARD auto GetSingleScatteringAlbedo( const core::float3& albedo, core::f32 g, core::f32 eta ) -> core::float3;

    /** The color a volume of single-scattering albedo rho shows, one channel. */
    MKT_NODISCARD auto GetEffectiveAlbedo( core::f32 rho, core::f32 g, core::f32 eta ) -> core::f32;

    /** The radial profile and its CDF for single-scattering albedo rho, in optical units. */
    MKT_NODISCARD auto BuildBssrdfProfile( const core::float3& rho, core::f32 g, core::f32 eta ) -> BssrdfProfile;

    /**
     * Spectral rendering evaluates the profile at each wavelength's own albedo ( PBRT 11.4.3 ), so it
     * needs the profile over all albedos: rows at single-scattering albedos spaced as PBRT's
     * BSSRDFTable spaces them, closer together near one where the profile changes fastest,
     *
     *   rho_j = ( 1 - e^( -8 j / ( N - 1 ) ) ) / ( 1 - e^-8 ),
     *
     * each with its effective albedo, to find a wavelength's rows by the colour it shows, and its
     * ( profile 2πr·S_r, CDF ) at BssrdfProfile's radii. It follows the material's BssrdfProfile in
     * the path tracer's scene data ( PathTracing_Bssrdf.slang ).
     */
    inline constexpr core::u32 kBssrdfAlbedoSamples{ 32 };

    /** The same for any albedo, for rendering with wavelengths. */
    struct SpectralBssrdfTable {
        eastl::array<core::f32, kBssrdfAlbedoSamples> mEffectiveAlbedo{};
        eastl::array<core::float2, kBssrdfAlbedoSamples * kBssrdfRadiusSamples> mProfile{}; /**< row after row */
    };

    /** A material's subsurface record in the scene data: its RGB profile, then its spectral table. */
    struct BssrdfRecord {
        BssrdfProfile mRgb{};
        SpectralBssrdfTable mSpectral{};
    };

    MKT_NODISCARD auto BuildSpectralBssrdfTable( core::f32 g, core::f32 eta ) -> SpectralBssrdfTable;
}

#endif// MIKOTO_MATERIAL_BSSRDF_HH
