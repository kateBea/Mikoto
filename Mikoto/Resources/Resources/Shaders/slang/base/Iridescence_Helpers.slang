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

// KHR_materials_iridescence, using Belcour/Barla's RGB thin-film approximation.
// https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_iridescence#iridescence-brdf
// https://github.com/KhronosGroup/glTF-Sample-Renderer/blob/main/source/Renderer/shaders/iridescence.glsl
// https://belcour.github.io/blog/research/publication/2017/05/01/brdf-thin-film.html

// This is an analytic Fresnel layer, shared by raster, thumbnails and tracing;
// it needs no spectral textures or separate render pass.
static const float kIridescencePi = 3.14159265358979323846;
static const float kIridescenceNanometersToMeters = 1e-9;
static const uint kIridescenceInterferenceOrders = 2;
static const float kIridescenceMaximumF0 = 0.9999;
static const float kIridescenceMinimumInterfaceProduct = 1e-5;
static const float kIridescenceVanishingFilmThickness = 0.03;

float GetIridescenceMaxComponent( float3 value ) {
    return max( value.x, max( value.y, value.z ) );
}

// ( factor, film IOR, thickness in nm ). Both samples are linear: factor R multiplies the
// strength; thickness G interpolates the authored endpoints (which may be reversed).
// Missing maps sample as 1. A zero-thickness film has no effect.
float3 GetIridescenceParameters( float4 settings, float factorSample, float thicknessSample ) {
    float thickness = lerp( settings.z, settings.w, thicknessSample );

    return float3( thickness > 0.0 ? settings.x * factorSample : 0.0, settings.y, thickness );
}

// Spectral sensitivity of the interference term at optical path difference OPD and phase
// shift phi, as XYZ Fourier-space Gaussian fits (Belcour/Barla), converted to linear RGB:
//
//   S( OPD, phi ) = a sqrt( 2 pi v ) cos( mu x + phi ) exp( -v x^2 ),   x = 2 pi OPD
//
// X adds a second Gaussian. The constants are the reference fit coefficients, not
// arbitrary RGB tint controls.
float3 EvaluateIridescenceSensitivity( float opticalPathDifference, float3 phaseShift ) {
    float phase = 2.0 * kIridescencePi * opticalPathDifference * kIridescenceNanometersToMeters;
    const float3 amplitude = float3( 5.4856e-13, 4.4201e-13, 5.2481e-13 );
    const float3 center = float3( 1.6810e6, 1.7953e6, 2.2084e6 );
    const float3 variance = float3( 4.3278e9, 9.3046e9, 6.6121e9 );
    const float secondaryAmplitude = 9.7470e-14;
    const float secondaryCenter = 2.2399e6;
    const float secondaryVariance = 4.5282e9;
    const float sensitivityNormalization = 1.0685e-7;

    float3 xyz = amplitude * sqrt( 2.0 * kIridescencePi * variance ) * cos( center * phase + phaseShift ) * exp( -phase * phase * variance );
    xyz.x += secondaryAmplitude * sqrt( 2.0 * kIridescencePi * secondaryVariance ) * cos( secondaryCenter * phase + phaseShift.x ) * exp( -secondaryVariance * phase * phase );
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
    filmIOR = lerp( outsideIOR, filmIOR, smoothstep( 0.0, kIridescenceVanishingFilmThickness, thickness ) );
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
    float returningPhase = filmIOR < outsideIOR ? 0.0 : kIridescencePi;

    // Infer an RGB substrate IOR from F0 as prescribed by Khronos, including
    // metallic base colours. Clamp only this inversion to avoid division by zero.
    float3 rootF0 = sqrt( clamp( baseF0, 0.0, kIridescenceMaximumF0 ) );
    float3 substrateIOR = ( 1.0 + rootF0 ) / ( 1.0 - rootF0 );
    float3 substrateRatio = ( substrateIOR - filmIOR ) / ( substrateIOR + filmIOR );
    float3 substrateF0 = substrateRatio * substrateRatio;
    float3 secondReflection = substrateF0 + ( 1.0 - substrateF0 ) * pow( 1.0 - cosineFilm, 5.0 );
    float3 substratePhase = float3( substrateIOR.x < filmIOR ? kIridescencePi : 0.0, substrateIOR.y < filmIOR ? kIridescencePi : 0.0, substrateIOR.z < filmIOR ? kIridescencePi : 0.0 );
    float opticalPathDifference = 2.0 * filmIOR * thickness * cosineFilm;
    float3 phaseShift = returningPhase + substratePhase;

    // Sum the DC component and the first two interference orders. Negative RGB
    // values from the spectral-to-RGB fit are outside the gamut and are clipped,
    // matching the reference; this is not a wavelength-by-wavelength path tracer.
    float3 interfaceProduct = clamp( firstReflection * secondReflection, kIridescenceMinimumInterfaceProduct, kIridescenceMaximumF0 );
    float3 rootProduct = sqrt( interfaceProduct );
    float3 multipleReflection = transmission * transmission * secondReflection / ( 1.0 - interfaceProduct );
    float3 reflectance = firstReflection + multipleReflection;
    float3 amplitude = multipleReflection - transmission;

    for ( uint order = 1; order <= kIridescenceInterferenceOrders; ++order ) {
        amplitude *= rootProduct;
        reflectance += 2.0 * amplitude * EvaluateIridescenceSensitivity( float( order ) * opticalPathDifference, float( order ) * phaseShift );
    }

    return max( reflectance, 0.0 );
}

float3 GetIridescenceLayerFresnel( float3 dielectricF0, float3 metalF0, float metallic, float cosine, float3 film ) {
    // Evaluate the two substrates separately before mixing: film interference is
    // nonlinear in F0, so applying it to an already blended F0 gives wrong hues.
    float3 dielectric = float3( 0.0 );
    float3 metal = float3( 0.0 );
    if ( metallic < 1.0 ) {
        dielectric = EvaluateThinFilmFresnel( 1.0, film.y, cosine, film.z, dielectricF0 );
    }

    if ( metallic > 0.0 ) {
        metal = EvaluateThinFilmFresnel( 1.0, film.y, cosine, film.z, metalF0 );
    }

    return lerp( dielectric, metal, metallic );
}

float GetIridescenceDiffuseTransmission( float3 dielectricF0, float cosine, float3 film ) {
    // Khronos uses one scalar attenuation for the diffuse substrate. Per-channel
    // subtraction would create an artificial complementary-colour diffuse lobe.
    float3 fresnel = EvaluateThinFilmFresnel( 1.0, film.y, cosine, film.z, dielectricF0 );
    return 1.0 - saturate( GetIridescenceMaxComponent( fresnel ) );
}
