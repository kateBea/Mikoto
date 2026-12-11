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

// Display-range mapping operators selected by the renderer. Each operator takes exposed
// linear HDR radiance c = exposure * L and returns display-encoded colour:
//
//   output = Map( c )^( 1 / gamma )
//
// Operator ids match renderer::ToneMappingType; ACES is the editor's default (0).

#pragma once

const static int c_ToneMapACES = 0;
const static int c_ToneMapLinear = 1;
const static int c_ToneMapReinhard = 2;
const static int c_ToneMapUncharted2 = 3;
const static int c_ToneMapKhronosNeutral = 4;

float3 EncodeGamma( float3 color, float gamma ) {
    return pow( color, float3( 1.0 / gamma ) );
}

// Hable's filmic curve (Uncharted 2), a rational shoulder and toe:
//
//   f( x ) = ( x ( A x + C B ) + D E ) / ( x ( A x + B ) + D F ) - E / F
//
// A shoulder strength, B linear strength, C linear angle, D toe strength,
// E toe numerator, F toe denominator.
// http://filmicworlds.com/blog/filmic-tonemapping-operators/
float3 Uncharted2Tonemap( float3 color ) {
    const float A = 0.15;
    const float B = 0.50;
    const float C = 0.10;
    const float D = 0.20;
    const float E = 0.02;
    const float F = 0.30;

    return ( ( color * ( A * color + C * B ) + D * E ) / ( color * ( A * color + B ) + D * F ) ) - ( E / F );
}

// The curve is normalized so the white point W = 11.2 maps to 1: f( c ) / f( W ).
float4 Tonemap_Uncharted2( float4 color, float exposure, float gamma ) {
    const float whitePoint = 11.2;

    float3 mapped = Uncharted2Tonemap( color.rgb * exposure ) / Uncharted2Tonemap( float3( whitePoint ) );

    return float4( EncodeGamma( mapped, gamma ), color.a );
}

// Reinhard: c / ( 1 + c ), applied per channel.
float3 Tonemap_Reinhard( float3 color ) {
    return color / ( 1.0 + color );
}

// Linear: clamp( c, 0, 1 ). No shoulder; values above 1 clip.
float4 Tonemap_Linear( float4 color, float exposure, float gamma ) {
    float3 mapped = saturate( color.rgb * exposure );

    return float4( EncodeGamma( mapped, gamma ), color.a );
}

// Narkowicz's fit of the ACES RRT + ODT:
//
//   f( c ) = clamp( c ( a c + b ) / ( c ( c' c + d ) + e ), 0, 1 )
//
// https://knarkowicz.wordpress.com/2016/01/06/aces-filmic-tone-mapping-curve/
float4 Tonemap_Aces( float4 color, float exposure, float gamma ) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;

    float3 exposed = color.rgb * exposure;
    float3 mapped = saturate( ( exposed * ( a * exposed + b ) ) / ( exposed * ( c * exposed + d ) + e ) );

    return float4( EncodeGamma( mapped, gamma ), color.a );
}

// Khronos PBR Neutral. Input and output are linear Rec. 709; output lies in [0, 1].
//
//   1. Toe:     subtract offset = x - 6.25 x^2 for x = min( r, g, b ) < 0.08, else 0.04
//   2. Below the start of compression s = 0.76 the colour passes through unchanged.
//   3. Shoulder: peak p = max( r, g, b ) compresses to p' = 1 - ( 1 - s )^2 / ( p + 1 - 2 s )
//   4. Desaturate towards p' by g = 1 - 1 / ( k ( p - p' ) + 1 ), with k = 0.15
//
// https://github.com/KhronosGroup/ToneMapping
// https://www.khronos.org/news/press/khronos-pbr-neutral-tone-mapper-released-for-true-to-life-color-rendering-of-3d-products
float4 Tonemap_KhronosNeutral( float4 inColor, float exposure, float gamma ) {
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;

    float3 color = inColor.rgb * exposure;

    float x = min( color.r, min( color.g, color.b ) );
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;

    float peak = max( color.r, max( color.g, color.b ) );
    if ( peak < startCompression ) {
        return float4( EncodeGamma( color, gamma ), inColor.a );
    }

    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / ( peak + d - startCompression );
    color *= newPeak / peak;

    float g = 1.0 - 1.0 / ( desaturation * ( peak - newPeak ) + 1.0 );
    color = lerp( color, newPeak * float3( 1.0 ), g );

    return float4( EncodeGamma( color, gamma ), inColor.a );
}

float4 ApplyToneMapping( float4 color, int type, float exposure, float gamma ) {
    exposure = max( exposure, 0.0 );
    gamma = max( gamma, 0.001 );

    switch ( type ) {
        case c_ToneMapLinear:
            return Tonemap_Linear( color, exposure, gamma );

        case c_ToneMapReinhard:
            return float4( EncodeGamma( Tonemap_Reinhard( color.rgb * exposure ), gamma ), color.a );

        case c_ToneMapUncharted2:
            return Tonemap_Uncharted2( color, exposure, gamma );

        case c_ToneMapKhronosNeutral:
            return Tonemap_KhronosNeutral( color, exposure, gamma );

        case c_ToneMapACES:
        default:
            return Tonemap_Aces( color, exposure, gamma );
    }
}
