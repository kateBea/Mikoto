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

// PBRT-derived portions: Copyright (c) 1998-2020 Matt Pharr, Wenzel Jakob,
// and Greg Humphreys. SPDX-License-Identifier: Apache-2.0

#include <cmath>

#include <Material/Bssrdf.hh>

namespace mikoto::material {
    using namespace mikoto::core;

    // Photon beam diffusion and Fresnel moments from PBRT v4.
    // https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.cpp
    // https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/util/scattering.cpp
    // https://pbr-book.org/3ed-2018/Light_Transport_II_Volume_Rendering/Subsurface_Scattering_Using_the_Diffusion_Equation
    static constexpr f32 kPi{ 3.14159265358979323846f };

    static auto FresnelMoment1( f32 eta ) -> f32 {
        const f32 e2{ eta * eta }, e3{ e2 * eta }, e4{ e3 * eta }, e5{ e4 * eta };
        if ( eta < 1 ) {
            return .45966f - 1.73965f * eta + 3.37668f * e2 - 3.904945f * e3 + 2.49277f * e4 - .68441f * e5;
        }
        return -4.61686f + 11.1136f * eta - 10.4646f * e2 + 5.11455f * e3 - 1.27198f * e4 + .12746f * e5;
    }

    static auto FresnelMoment2( f32 eta ) -> f32 {
        const f32 e2{ eta * eta }, e3{ e2 * eta }, e4{ e3 * eta }, e5{ e4 * eta };
        if ( eta < 1 ) {
            return .27614f - .87350f * eta + 1.12077f * e2 - .65095f * e3 + .07883f * e4 + .04860f * e5;
        }
        const f32 inverse{ 1 / eta };
        return -547.033f + 45.3087f * inverse * inverse * inverse - 218.725f * inverse * inverse +
               458.843f * inverse + 404.557f * eta - 189.519f * e2 + 54.9327f * e3 - 9.00603f * e4 + .63942f * e5;
    }

    static auto FresnelDielectric( f32 cosine, f32 eta ) -> f32 {
        if ( cosine < 0 ) {
            cosine = -cosine;
            eta = 1 / eta;
        }
        const f32 sine2{ ( 1 - cosine * cosine ) / ( eta * eta ) };
        if ( sine2 >= 1 ) {
            return 1;
        }
        const f32 transmitted{ std::sqrt( 1 - sine2 ) };
        const f32 parallel{ ( eta * cosine - transmitted ) / ( eta * cosine + transmitted ) };
        const f32 perpendicular{ ( cosine - eta * transmitted ) / ( cosine + eta * transmitted ) };
        return .5f * ( parallel * parallel + perpendicular * perpendicular );
    }

    static auto BeamDiffusionMS( f32 scattering, f32 absorption, f32 g, f32 eta, f32 radius ) -> f32 {
        const f32 reducedS{ scattering * ( 1 - g ) }, reducedT{ absorption + reducedS };
        const f32 albedo{ reducedS / reducedT };
        const f32 diffusion{ ( 2 * absorption + reducedS ) / ( 3 * reducedT * reducedT ) };
        const f32 transport{ std::sqrt( absorption / diffusion ) };
        const f32 moment1{ FresnelMoment1( eta ) }, moment2{ FresnelMoment2( eta ) };
        const f32 extrapolation{ -2 * diffusion * ( 1 + 3 * moment2 ) / ( 1 - 2 * moment1 ) };
        const f32 phiScale{ .25f * ( 1 - 2 * moment1 ) }, eScale{ .5f * ( 1 - 3 * moment2 ) };
        f32 result{};

        for ( u32 i{}; i < 100; ++i ) {
            const f32 realZ{ -std::log1p( -( i + .5f ) / 100 ) / reducedT };
            const f32 virtualZ{ -realZ + 2 * extrapolation };
            const f32 realD{ std::hypot( radius, realZ ) }, virtualD{ std::hypot( radius, virtualZ ) };
            const f32 realExp{ std::exp( -transport * realD ) }, virtualExp{ std::exp( -transport * virtualD ) };
            const f32 phi{ ( realExp / realD - virtualExp / virtualD ) / ( 4 * kPi * diffusion ) };
            const f32 irradiance{ ( realZ * ( 1 + transport * realD ) * realExp / ( realD * realD * realD ) -
                                     virtualZ * ( 1 + transport * virtualD ) * virtualExp / ( virtualD * virtualD * virtualD ) ) / ( 4 * kPi ) };
            const f32 correction{ 1 - std::exp( -2 * reducedT * ( realD + realZ ) ) };
            result += correction * albedo * albedo * ( phi * phiScale + irradiance * eScale );
        }
        return result / 100;
    }

    static auto BeamDiffusionSS( f32 scattering, f32 absorption, f32 g, f32 eta, f32 radius ) -> f32 {
        const f32 extinction{ absorption + scattering }, albedo{ scattering / extinction };
        const f32 critical{ radius * std::sqrt( eta * eta - 1 ) };
        f32 result{};

        for ( u32 i{}; i < 100; ++i ) {
            const f32 depth{ critical - std::log1p( -( i + .5f ) / 100 ) / extinction };
            const f32 distance{ std::hypot( radius, depth ) }, cosine{ depth / distance };
            const f32 denominator{ 1 + g * g + 2 * g * cosine };
            const f32 phase{ ( 1 - g * g ) / ( 4 * kPi * denominator * std::sqrt( denominator ) ) };
            result += albedo * std::exp( -extinction * ( distance + critical ) ) * phase *
                      ( 1 - FresnelDielectric( -cosine, eta ) ) * cosine / ( distance * distance );
        }
        return result / 100;
    }

    // Radii of the tabulated profile in optical units ( mean free paths ): zero, then a geometric
    // series from the first step, long enough to hold all but a vanishing tail of the diffusion.
    static constexpr f32 kFirstOpticalRadius{ .0025f };
    static constexpr f32 kOpticalRadiusGrowth{ 1.2f };

    // An albedo of one makes the diffusion coefficient infinite; this keeps a tiny absorption.
    static constexpr f32 kMaximumAlbedo{ 1.0f - 1e-6f };

    // Bisection steps that invert the effective albedo: 2⁻¹⁶ is below any colour's precision.
    static constexpr u32 kAlbedoInversionSteps{ 16 };

    MKT_NODISCARD static auto GetOpticalRadius( const u32 index, const f32 previous ) -> f32 {
        return index == 0 ? 0.0f : index == 1 ? kFirstOpticalRadius : previous * kOpticalRadiusGrowth;
    }

    // The radial profile 2πr·S_r( r ) of single-scattering albedo rho at an optical radius, in a
    // medium of unit extinction ( PBRT's BSSRDFTable ).
    MKT_NODISCARD static auto EvaluateProfile( const f32 rho, const f32 g, const f32 eta, const f32 radius ) -> f32 {
        const f32 scattering{ glm::min( rho, kMaximumAlbedo ) };
        const f32 absorption{ 1.0f - scattering };
        const f32 value{ BeamDiffusionSS( scattering, absorption, g, eta, radius ) + BeamDiffusionMS( scattering, absorption, g, eta, radius ) };
        return glm::max( 0.0f, 2.0f * kPi * radius * value );
    }

    // The effective ( multiple-scattering ) albedo of rho: the profile's integral over the surface,
    // rho_eff = ∫ 2πr·S_r( r ) dr, by the trapezoid rule on the profile's radii.
    MKT_NODISCARD static auto GetEffectiveAlbedo( const f32 rho, const f32 g, const f32 eta ) -> f32 {
        f32 radius{};
        f32 previousRadius{};
        f32 previousValue{};
        f32 integral{};

        for ( u32 i{}; i < kBssrdfRadiusSamples; ++i ) {
            radius = GetOpticalRadius( i, radius );
            const f32 value{ EvaluateProfile( rho, g, eta, radius ) };
            integral += i > 0 ? 0.5f * ( radius - previousRadius ) * ( value + previousValue ) : 0.0f;
            previousRadius = radius;
            previousValue = value;
        }

        return integral;
    }

    auto GetSingleScatteringAlbedo( const float3& albedo, const f32 g, const f32 eta ) -> float3 {
        float3 result{};

        // rho_eff grows monotonically with rho, so bisection finds the rho that reaches the colour.
        for ( u32 c{}; c < 3; ++c ) {
            const f32 target{ glm::clamp( albedo[c], 0.0f, 1.0f ) };
            f32 low{};
            f32 high{ kMaximumAlbedo };

            for ( u32 step{}; step < kAlbedoInversionSteps; ++step ) {
                const f32 middle{ 0.5f * ( low + high ) };
                ( GetEffectiveAlbedo( middle, g, eta ) < target ? low : high ) = middle;
            }

            result[c] = 0.5f * ( low + high );
        }

        return result;
    }

    auto BuildBssrdfProfile( const float3& rho, const f32 g, const f32 eta ) -> BssrdfProfile {
        BssrdfProfile result{};
        f32 radius{};

        for ( u32 i{}; i < kBssrdfRadiusSamples; ++i ) {
            radius = GetOpticalRadius( i, radius );
            auto& profile{ result.mProfile[i] };
            profile.x = radius;

            for ( u32 c{}; c < 3; ++c ) {
                profile[c + 1] = EvaluateProfile( rho[c], g, eta, radius );

                if ( i > 0 ) {
                    result.mCDF[i][c + 1] = result.mCDF[i - 1][c + 1] +
                        .5f * ( radius - result.mProfile[i - 1].x ) * ( profile[c + 1] + result.mProfile[i - 1][c + 1] );
                }
            }
        }
        return result;
    }

    // PBRT's spacing of the table's albedos ( BSSRDFTable's rhoSamples ).
    static constexpr f32 kAlbedoSpacing{ 8.0f };

    auto BuildSpectralBssrdfTable( const f32 g, const f32 eta ) -> SpectralBssrdfTable {
        SpectralBssrdfTable table{};
        const f32 normalization{ 1.0f - std::exp( -kAlbedoSpacing ) };

        for ( u32 row{}; row < kBssrdfAlbedoSamples; ++row ) {
            const f32 rho{ ( 1.0f - std::exp( -kAlbedoSpacing * static_cast<f32>( row ) / static_cast<f32>( kBssrdfAlbedoSamples - 1 ) ) ) / normalization };
            f32 radius{};
            f32 previousRadius{};

            for ( u32 i{}; i < kBssrdfRadiusSamples; ++i ) {
                radius = GetOpticalRadius( i, radius );
                auto &entry{ table.mProfile[row * kBssrdfRadiusSamples + i] };
                entry.x = EvaluateProfile( rho, g, eta, radius );
                entry.y = i > 0 ? table.mProfile[row * kBssrdfRadiusSamples + i - 1].y +
                                      0.5f * ( radius - previousRadius ) * ( entry.x + table.mProfile[row * kBssrdfRadiusSamples + i - 1].x )
                                : 0.0f;
                previousRadius = radius;
            }

            // The profile's integral is the albedo the surface shows ( GetEffectiveAlbedo ).
            table.mEffectiveAlbedo[row] = table.mProfile[row * kBssrdfRadiusSamples + kBssrdfRadiusSamples - 1].y;
        }

        return table;
    }
}
