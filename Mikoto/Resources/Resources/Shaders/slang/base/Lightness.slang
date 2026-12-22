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

// How bright a colour looks, which its luminance alone misses: saturated colours look brighter than
// a grey of the same luminance ( the Helmholtz-Kohlrausch effect ). Fairchild and Pirrotta correct
// CIELAB's lightness L* by hue angle h and chroma C*:
//
//   L** = L* + ( 2.5 - 0.025 L* ) ( 0.116 | sin( ( h - 90 deg ) / 2 ) | + 0.085 ) C*
//
// Fairchild and Pirrotta, "Predicting the Lightness of Chromatic Object Colors Using CIELAB",
// Color Research and Application 16(6), 1991. For game graphics: https://alextardif.com/Lightness.html

#pragma once

#include "Luminance.slang"

// Linear Rec. 709 to CIE XYZ relative to its white, D65: white maps to ( 1, 1, 1 ).
static const float3x3 kRec709ToWhiteXyz = float3x3(
    0.433891, 0.376235, 0.189874,
    0.212600, 0.715200, 0.072200,
    0.017725, 0.109447, 0.872828 );

// CIELAB: L* = 116 f( Y ) - 16, a* = 500 ( f( X ) - f( Y ) ), b* = 200 ( f( Y ) - f( Z ) ), with f a
// cube root that turns into a line near black.
static const float kLabLinearLimit = 216.0 / 24389.0;
static const float kLabLinearSlope = 24389.0 / 27.0;
static const float kLabScale = 116.0;
static const float kLabOffset = 16.0;
static const float kLabA = 500.0;
static const float kLabB = 200.0;

// L** as above.
static const float kLightnessGain = 2.5;
static const float kLightnessGainFalloff = 0.025;
static const float kLightnessHueWeight = 0.116;
static const float kLightnessBase = 0.085;

// CIELAB describes surfaces next to a white, and HDR radiance has none. Every colour is judged as if
// its luminance were middle grey's.
static const float kLightnessReference = 0.18;
static const float kSmallestLightnessLuminance = 1.0e-8;

float3 GetLabResponse( float3 xyz ) {
    return select( xyz > kLabLinearLimit, pow( max( xyz, 0.0 ), 1.0 / 3.0 ), ( kLabLinearSlope * xyz + kLabOffset ) / kLabScale );
}

// The luminance of the grey that looks as bright as the colour, over the colour's own luminance: 1 for
// greys, up to about 5 for a saturated blue. The brightness of the colour doesn't change it.
float GetLightnessScale( float3 color ) {
    color = max( color, 0.0 );
    float luminance = GetLuminance( color );

    if ( luminance < kSmallestLightnessLuminance ) {
        return 1.0;
    }

    float3 response = GetLabResponse( mul( kRec709ToWhiteXyz, color * ( kLightnessReference / luminance ) ) );
    float lightness = kLabScale * response.y - kLabOffset;
    float2 opponent = float2( kLabA * ( response.x - response.y ), kLabB * ( response.y - response.z ) );
    float chroma = length( opponent );

    // Half-angle identity, with sin h = b* / C*: | sin( ( h - 90 deg ) / 2 ) | = sqrt( ( 1 - sin h ) / 2 ).
    float hue = sqrt( saturate( 0.5 - 0.5 * opponent.y / max( chroma, 1.0e-6 ) ) );
    float correction = ( kLightnessGain - kLightnessGainFalloff * lightness ) * ( kLightnessHueWeight * hue + kLightnessBase ) * chroma;

    // Back to a luminance; both sides stay on the cube root, far from black.
    float corrected = ( lightness + correction + kLabOffset ) / kLabScale;
    return corrected * corrected * corrected / kLightnessReference;
}
