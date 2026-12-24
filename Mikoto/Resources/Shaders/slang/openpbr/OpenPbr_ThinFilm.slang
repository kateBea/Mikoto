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

#pragma once

// OpenPBR's thin film ( thin_film_weight, thickness, ior ) and KHR_materials_iridescence: the Airy
// reflectance of a dielectric film over a substrate, after Belcour and Barla, "A Practical Extension to
// Microfacet Theory for the Modeling of Varying Iridescence" ( SIGGRAPH 2017 ). The spectral path
// evaluates it per wavelength; RGB rendering integrates it against the colour matching functions.
// https://belcour.github.io/blog/research/publication/2017/05/01/brdf-thin-film.html

#include "../pbrt/Scattering.slang"

// The film's optics: thickness in nanometres, two interference orders after the DC term, F0 kept
// below one where the substrate's index is inferred from it, and the interface product above zero.
static const float kThinFilmNanometersToMeters = 1e-9;
static const uint kThinFilmInterferenceOrders = 2;
static const float kThinFilmMaximumF0 = 0.9999;
static const float kThinFilmMinimumInterfaceProduct = 1e-5;
// Below this thickness ( nm ) the film fades into its surroundings instead of keeping a second interface.
static const float kThinFilmVanishingThickness = 0.03;

// Spectral sensitivity of the interference term at optical path difference OPD and phase
// shift phi, as XYZ Fourier-space Gaussian fits (Belcour/Barla), converted to linear RGB:
//
//   S( OPD, phi ) = a sqrt( 2 pi v ) cos( mu x + phi ) exp( -v x^2 ),   x = 2 pi OPD
//
// X adds a second Gaussian. The constants are the reference fit coefficients, not
// arbitrary RGB tint controls.
float3 EvaluateThinFilmSensitivity( float opticalPathDifference, float3 phaseShift ) {
    float phase = 2.0 * kPi * opticalPathDifference * kThinFilmNanometersToMeters;
    const float3 amplitude = float3( 5.4856e-13, 4.4201e-13, 5.2481e-13 );
    const float3 center = float3( 1.6810e6, 1.7953e6, 2.2084e6 );
    const float3 variance = float3( 4.3278e9, 9.3046e9, 6.6121e9 );
    const float secondaryAmplitude = 9.7470e-14;
    const float secondaryCenter = 2.2399e6;
    const float secondaryVariance = 4.5282e9;
    const float sensitivityNormalization = 1.0685e-7;

    float3 xyz = amplitude * sqrt( 2.0 * kPi * variance ) * cos( center * phase + phaseShift ) * exp( -phase * phase * variance );
    xyz.x += secondaryAmplitude * sqrt( 2.0 * kPi * secondaryVariance ) * cos( secondaryCenter * phase + phaseShift.x ) * exp( -secondaryVariance * phase * phase );
    xyz /= sensitivityNormalization;

    // Explicit rows avoid transposing the reference's GLSL column-major matrix
    // when compiling Slang for different graphics APIs. The result is linear RGB.
    return float3( dot( float3( 3.2404542, -1.5371385, -0.4985314 ), xyz ),
        dot( float3( -0.9692660, 1.8760108, 0.0415560 ), xyz ),
        dot( float3( 0.0556434, -0.2040259, 1.0572252 ), xyz ) );
}

// Airy reflectance of a thin film of IOR eta_2 and thickness d over a substrate with F0,
// seen from a medium eta_1 (Belcour/Barla):
//
//   cos_2  = sqrt( 1 - ( eta_1 / eta_2 )^2 ( 1 - cos_1^2 ) )        Snell inside the film
//   OPD    = 2 eta_2 d cos_2                                         optical path difference
//   R12, R23 by Schlick; T121 = 1 - R12; phase shifts pi on reflection off a denser medium
//   R      = R12 + T121^2 R23 / ( 1 - R12 R23 )
//          + sum_m 2 C_m S( m OPD, m phi ),   C_m = ( T121^2 R23 / ( 1 - R12 R23 ) - T121 ) ( R12 R23 )^( m / 2 )
//
// Two interference orders follow the DC term. The substrate IOR is inferred per channel
// from F0: eta_3 = ( 1 + sqrt( F0 ) ) / ( 1 - sqrt( F0 ) ).
float3 EvaluateThinFilmFresnel( float outsideIOR, float filmIOR, float cosine, float thickness, float3 baseF0 ) {
    // Let a vanishing film merge with its surroundings instead of retaining a
    // spurious second interface.
    filmIOR = lerp( outsideIOR, filmIOR, smoothstep( 0.0, kThinFilmVanishingThickness, thickness ) );
    float indexRatio = outsideIOR / filmIOR;
    float cosineFilmSquared = 1.0 - indexRatio * indexRatio * ( 1.0 - cosine * cosine );
    if ( cosineFilmSquared < 0.0 ) {
        return float3( 1.0 );
    }

    float cosineFilm = sqrt( cosineFilmSquared );
    float interfaceRatio = ( filmIOR - outsideIOR ) / ( filmIOR + outsideIOR );
    float interfaceF0 = interfaceRatio * interfaceRatio;
    float firstReflection = interfaceF0 + ( 1.0 - interfaceF0 ) * pow( 1.0 - cosine, 5.0 );
    float transmission = 1.0 - firstReflection;
    float returningPhase = filmIOR < outsideIOR ? 0.0 : kPi;

    // Infer an RGB substrate IOR from F0 as prescribed by Khronos, including
    // metallic base colours. Clamp only this inversion to avoid division by zero.
    float3 rootF0 = sqrt( clamp( baseF0, 0.0, kThinFilmMaximumF0 ) );
    float3 substrateIOR = ( 1.0 + rootF0 ) / ( 1.0 - rootF0 );
    float3 substrateRatio = ( substrateIOR - filmIOR ) / ( substrateIOR + filmIOR );
    float3 substrateF0 = substrateRatio * substrateRatio;
    float3 secondReflection = substrateF0 + ( 1.0 - substrateF0 ) * pow( 1.0 - cosineFilm, 5.0 );
    float3 substratePhase = float3( substrateIOR.x < filmIOR ? kPi : 0.0, substrateIOR.y < filmIOR ? kPi : 0.0, substrateIOR.z < filmIOR ? kPi : 0.0 );
    float opticalPathDifference = 2.0 * filmIOR * thickness * cosineFilm;
    float3 phaseShift = returningPhase + substratePhase;

    // Sum the DC component and the first two interference orders. Negative RGB
    // values from the spectral-to-RGB fit are outside the gamut and are clipped,
    // matching the reference; this is not a wavelength-by-wavelength path tracer.
    float3 interfaceProduct = clamp( firstReflection * secondReflection, kThinFilmMinimumInterfaceProduct, kThinFilmMaximumF0 );
    float3 rootProduct = sqrt( interfaceProduct );
    float3 multipleReflection = transmission * transmission * secondReflection / ( 1.0 - interfaceProduct );
    float3 reflectance = firstReflection + multipleReflection;
    float3 amplitude = multipleReflection - transmission;

    for ( uint order = 1; order <= kThinFilmInterferenceOrders; ++order ) {
        amplitude *= rootProduct;
        reflectance += 2.0 * amplitude * EvaluateThinFilmSensitivity( float( order ) * opticalPathDifference, float( order ) * phaseShift );
    }

    return max( reflectance, 0.0 );
}

/** A thin film over a substrate of normal reflectance F0 ( Belcour and
 *  Barla 2017 ), at each wavelength of the path. The Airy sum of the film's reflections is
 *
 *    R( lambda ) = R12 + T121^2 R23 / ( 1 - R12 R23 ) + sum_m 2 C_m cos( m ( 2 pi OPD / lambda + phi ) ),
 *    C_m = ( T121^2 R23 / ( 1 - R12 R23 ) - T121 ) ( R12 R23 )^( m / 2 ),   OPD = 2 eta_film d cos theta_film
 *
 *  with the interfaces, phase shifts phi and interference orders of EvaluateThinFilmFresnel, whose
 *  RGB version integrates the same cosines against the colour matching functions. RGB rendering
 *  ( lambda = 0 ) uses that version. */
SampledSpectrum EvaluateThinFilm( float3 film, float cosine, SampledSpectrum baseF0, float4 lambda ) {
    if ( lambda.x <= 0.0 ) {
        return RgbLanes( EvaluateThinFilmFresnel( 1.0, film.y, cosine, film.z, baseF0.xyz ) );
    }

    float outsideIOR = 1.0;
    float thickness = film.z;
    float filmIOR = lerp( outsideIOR, film.y, smoothstep( 0.0, kThinFilmVanishingThickness, thickness ) );
    float indexRatio = outsideIOR / filmIOR;
    float cosineFilmSquared = 1.0 - indexRatio * indexRatio * ( 1.0 - cosine * cosine );

    if ( cosineFilmSquared < 0.0 ) {
        return SampledSpectrum( 1.0 );
    }

    float cosineFilm = sqrt( cosineFilmSquared );
    float interfaceRatio = ( filmIOR - outsideIOR ) / ( filmIOR + outsideIOR );
    float interfaceF0 = interfaceRatio * interfaceRatio;
    float firstReflection = interfaceF0 + ( 1.0 - interfaceF0 ) * pow( 1.0 - cosine, 5.0 );
    float transmission = 1.0 - firstReflection;
    float returningPhase = filmIOR < outsideIOR ? 0.0 : kPi;

    // The substrate's index from its F0 at each wavelength, as the RGB version does per channel.
    SampledSpectrum rootF0 = sqrt( clamp( baseF0, 0.0, kThinFilmMaximumF0 ) );
    SampledSpectrum substrateIOR = ( 1.0 + rootF0 ) / ( 1.0 - rootF0 );
    SampledSpectrum substrateRatio = ( substrateIOR - filmIOR ) / ( substrateIOR + filmIOR );
    SampledSpectrum substrateF0 = substrateRatio * substrateRatio;
    SampledSpectrum secondReflection = substrateF0 + ( 1.0 - substrateF0 ) * pow( 1.0 - cosineFilm, 5.0 );
    SampledSpectrum phaseShift = returningPhase + select( substrateIOR < filmIOR, SampledSpectrum( kPi ), SampledSpectrum( 0.0 ) );
    float opticalPathDifference = 2.0 * filmIOR * thickness * cosineFilm;
    SampledSpectrum phase = kTwoPi * opticalPathDifference / lambda + phaseShift;

    SampledSpectrum interfaceProduct = clamp( firstReflection * secondReflection, kThinFilmMinimumInterfaceProduct, kThinFilmMaximumF0 );
    SampledSpectrum rootProduct = sqrt( interfaceProduct );
    SampledSpectrum multipleReflection = transmission * transmission * secondReflection / ( 1.0 - interfaceProduct );
    SampledSpectrum reflectance = firstReflection + multipleReflection;
    SampledSpectrum amplitude = multipleReflection - transmission;

    for ( uint order = 1; order <= kThinFilmInterferenceOrders; ++order ) {
        amplitude *= rootProduct;
        reflectance += 2.0 * amplitude * cos( float( order ) * phase );
    }

    return max( reflectance, 0.0 );
}
