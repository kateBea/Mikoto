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

// The output transform: scene radiance to the display. Each operator maps exposed scene-linear
// Rec.709 colour c = exposure × L to display-linear Rec.709 in [ 0, 1 ], and the display output
// then encodes it:
//
//   SDR     the sRGB transfer function ( IEC 61966-2-1 )
//   HDR10   display-linear × paper white, in nits, clipped at the peak, converted to Rec.2020 and
//           PQ-encoded ( SMPTE ST 2084 )
//
// ACES 2.0 is too large to evaluate per pixel ( its JMh gamut mapping and tone scale ): OpenColorIO
// bakes its SDR and HDR output transforms into 3D LUTs that also encode ( ToneMapping/Aces2Luts.bin,
// TonemapModule ), sampled through a log2 shaper. Operator ids match graphics::ToneMapper.

#pragma once

#include "Memory_Helpers.slang"
#include "Srgb_Helpers.slang"
#include "Tonemap_GranTurismo.slang"

const static int kToneMapAces = 0;
const static int kToneMapLinear = 1;
const static int kToneMapReinhard = 2;
const static int kToneMapUncharted2 = 3;
const static int kToneMapKhronosNeutral = 4;
const static int kToneMapAgX = 5;
const static int kToneMapGranTurismo = 6;

// DisplayOutput.mEncoding, mirroring graphics::DisplayEncoding.
static const uint kDisplayEncodingSrgb = 0;
static const uint kDisplayEncodingPq = 1;

// A LUT index that names no texture: ACES then falls back to AgX.
static const uint kInvalidToneMapLut = 0xffffffffu;

// Mirrors graphics::DisplayOutput ( TonemapModule ).
struct DisplayOutput {
    uint mEncoding;
    float mPaperWhite;// nits of display-referred 1.0 in HDR10
    float mPeak;      // the display's peak luminance, nits
    uint mLutSampler;
    uint mSdrLut;     // ACES 2.0 SDR 100 nits ( Rec.709 ), sRGB-encoded
    uint mHdrLut;     // ACES 2.0 HDR 1000 nits ( Rec.2020 ), PQ-encoded
    float mLutLogMin; // the shaper's log2 range of exposed scene-linear values
    float mLutLogMax;
};

// The compatibility renderer binds no bindless texture arrays: its tone mapping defines
// MKT_TONEMAP_WITHOUT_LUTS, and ACES 2.0 always takes its AgX fallback there.
#if !defined( MKT_TONEMAP_WITHOUT_LUTS )
MKT_DECLARE_TEXTURE_SRV( Texture3D ) toneMapLuts;
MKT_DECLARE_SAMPLERS toneMapLutSamplers;
#endif

// SDR output without LUTs: thumbnails and previews.
DisplayOutput MakeSrgbDisplayOutput() {
    DisplayOutput output = ( DisplayOutput )0;
    output.mEncoding = kDisplayEncodingSrgb;
    output.mSdrLut = kInvalidToneMapLut;
    output.mHdrLut = kInvalidToneMapLut;
    return output;
}

// PQ ( SMPTE ST 2084 ), the HDR10 signal for absolute luminance Y = nits / 10,000:
//
//   E = ( ( c1 + c2 Y^m1 ) / ( 1 + c3 Y^m1 ) )^m2
static const float kPqMaxNits = 10000.0;
static const float kPqM1 = 2610.0 / 16384.0;
static const float kPqM2 = 2523.0 / 4096.0 * 128.0;
static const float kPqC1 = 3424.0 / 4096.0;
static const float kPqC2 = 2413.0 / 4096.0 * 32.0;
static const float kPqC3 = 2392.0 / 4096.0 * 32.0;

float3 EncodePq( float3 nits ) {
    float3 y = pow( saturate( nits / kPqMaxNits ), kPqM1 );
    return pow( ( kPqC1 + kPqC2 * y ) / ( 1.0 + kPqC3 * y ), kPqM2 );
}

// Rec.709 to Rec.2020 primaries, both D65 ( ITU-R BT.2087 ), applied as mul( matrix, colour ).
static const float3x3 kRec709ToRec2020 = float3x3(
    0.6274040, 0.3292820, 0.0433136,
    0.0690970, 0.9195400, 0.0113612,
    0.0163916, 0.0880132, 0.8955950 );

static const float3x3 kRec2020ToRec709 = float3x3(
    1.6604910, -0.5876411, -0.0728499,
    -0.1245505, 1.1328999, -0.0083494,
    -0.0181508, -0.1005789, 1.1187297 );

// Display-linear Rec.709 in [ 0, 1 ] to the output's signal.
float3 EncodeDisplay( float3 display, DisplayOutput output ) {
    if ( output.mEncoding == kDisplayEncodingPq ) {
        float3 nits = min( saturate( display ) * output.mPaperWhite, output.mPeak );
        return EncodePq( max( mul( kRec709ToRec2020, nits ), 0.0 ) );
    }
    return EncodeSrgb( display );
}

// Hable's filmic curve (Uncharted 2), a rational shoulder and toe:
//
//   f( x ) = ( x ( A x + C B ) + D E ) / ( x ( A x + B ) + D F ) - E / F
//
// A shoulder strength, B linear strength, C linear angle, D toe strength,
// E toe numerator, F toe denominator. Normalized so the white point W = 11.2 maps to 1.
// http://filmicworlds.com/blog/filmic-tonemapping-operators/
// Middle grey ( 0.18 ) shows as the same grey with every operator that shapes the picture: 10 % of
// white, 89 of 255 in sRGB, which is where ACES 2.0 puts it ( 10 of 100 nits ). Switching the operator
// then changes contrast and color, not brightness. Each factor solves f( 0.18 k ) = 0.1. Khronos Neutral
// and linear stay as they are: they exist to keep colors exact.
static const float kUncharted2GreyScale = 1.52486;
static const float kReinhardGreyScale = 0.617284;
static const float kAgxGreyScale = 0.433006;

float3 Uncharted2Tonemap( float3 color ) {
    const float A = 0.15;
    const float B = 0.50;
    const float C = 0.10;
    const float D = 0.20;
    const float E = 0.02;
    const float F = 0.30;

    return ( ( color * ( A * color + C * B ) + D * E ) / ( color * ( A * color + B ) + D * F ) ) - ( E / F );
}

float3 Tonemap_Uncharted2( float3 color ) {
    const float whitePoint = 11.2;
    return Uncharted2Tonemap( color * kUncharted2GreyScale ) / Uncharted2Tonemap( float3( whitePoint ) );
}

// Reinhard: c / ( 1 + c ), applied per channel.
float3 Tonemap_Reinhard( float3 color ) {
    color *= kReinhardGreyScale;
    return color / ( 1.0 + color );
}

// Khronos PBR Neutral. Input and output are linear Rec. 709; output lies in [0, 1].
//
//   1. Toe:     subtract offset = x - 6.25 x^2 for x = min( r, g, b ) < 0.08, else 0.04
//   2. Below the start of compression s = 0.76 the colour passes through unchanged.
//   3. Shoulder: peak p = max( r, g, b ) compresses to p' = 1 - ( 1 - s )^2 / ( p + 1 - 2 s )
//   4. Desaturate towards p' by g = 1 - 1 / ( k ( p - p' ) + 1 ), with k = 0.15
//
// https://github.com/KhronosGroup/ToneMapping
float3 Tonemap_KhronosNeutral( float3 color ) {
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;

    float x = min( color.r, min( color.g, color.b ) );
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;

    float peak = max( color.r, max( color.g, color.b ) );
    if ( peak < startCompression ) {
        return color;
    }

    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / ( peak + d - startCompression );
    color *= newPeak / peak;

    float g = 1.0 - 1.0 / ( desaturation * ( peak - newPeak ) + 1.0 );
    return lerp( color, newPeak * float3( 1.0 ), g );
}

// AgX ( Troy Sobotka; Blender's default view since 4.0 ), in its common analytic form:
//
//   1. inset:  the colour moves into AgX's working primaries ( kAgxInset ), pulled towards the
//              achromatic axis so bright saturated colours desaturate as film does
//   2. log:    x = ( clamp( log2 c, min, max ) - min ) / ( max - min ), 16.5 stops around mid grey
//   3. curve:  the sigmoid fitted by a sixth-degree polynomial in x
//   4. outset: back towards Rec.709 ( kAgxOutset ), restoring some saturation
//   5. the result is display-encoded for a 2.2 power: raised to 2.2 for display-linear output
//
// https://github.com/sobotka/AgX
// https://iolite-engine.com/blog_posts/minimal_agx_implementation
// Rows apply as mul( colour, matrix ).
static const float3x3 kAgxInset = float3x3(
    0.842479062253094, 0.0423282422610123, 0.0423756549057051,
    0.0784335999999992, 0.878468636469772, 0.0784336,
    0.0792237451477643, 0.0791661274605434, 0.879142973793104 );
static const float3x3 kAgxOutset = float3x3(
    1.19687900512017, -0.0528968517574562, -0.0529716355144438,
    -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
    -0.0990297440797205, -0.0989611768448433, 1.15107367264116 );
static const float kAgxMinEv = -12.47393;
static const float kAgxMaxEv = 4.026069;
static const float kAgxDisplayGamma = 2.2;
static const float kAgxSmallestValue = 1.0e-10;

float3 AgxContrast( float3 x ) {
    float3 x2 = x * x;
    float3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}

float3 Tonemap_AgX( float3 color ) {
    float3 x = mul( max( color, 0.0 ) * kAgxGreyScale, kAgxInset );
    x = ( clamp( log2( max( x, kAgxSmallestValue ) ), kAgxMinEv, kAgxMaxEv ) - kAgxMinEv ) / ( kAgxMaxEv - kAgxMinEv );
    x = mul( AgxContrast( x ), kAgxOutset );
    return pow( saturate( x ), kAgxDisplayGamma );
}

// ACES 2.0 through the baked LUT: the shaper puts entry i of N at 2^( min + i / ( N - 1 ) ( max - min ) ),
// and texel centres sit at ( i + 0.5 ) / N. The LUT's values are already the output's signal.
#if !defined( MKT_TONEMAP_WITHOUT_LUTS )
float3 Tonemap_Aces2( float3 color, uint lut, DisplayOutput output ) {
    Texture3D table = toneMapLuts[NonUniformResourceIndex( lut )];
    uint width;
    uint height;
    uint depth;
    table.GetDimensions( width, height, depth );

    float3 shaped = saturate( ( log2( max( color, exp2( output.mLutLogMin ) ) ) - output.mLutLogMin ) / ( output.mLutLogMax - output.mLutLogMin ) );
    float3 coordinate = ( shaped * float( width - 1 ) + 0.5 ) / float( width );
    return table.SampleLevel( toneMapLutSamplers[output.mLutSampler], coordinate, 0 ).rgb;
}
#endif

// The output's signal: on an HDR screen this operator uses all of its brightness. White paper stands where
// the operator has it on an SDR screen of 250 nits, moved to the output's paper white.
float3 Tonemap_GranTurismo( float3 color, DisplayOutput output ) {
    float3 wide = max( mul( kRec709ToRec2020, color ), 0.0 ) * kGt7GreyScale;

    if ( output.mEncoding == kDisplayEncodingPq ) {
        float nitsPerUnit = output.mPaperWhite / kGt7SdrPeak;
        return EncodePq( ApplyGranTurismoCurve( wide, max( output.mPeak / nitsPerUnit, kGt7SdrPeak ) ) * nitsPerUnit );
    }

    return EncodeSrgb( saturate( mul( kRec2020ToRec709, ApplyGranTurismoCurve( wide, kGt7SdrPeak ) / kGt7SdrPeak ) ) );
}

float4 ApplyToneMapping( float4 color, int type, float exposure, DisplayOutput output ) {
    float3 exposed = max( color.rgb, 0.0 ) * max( exposure, 0.0 );

    if ( type == kToneMapAces ) {
#if !defined( MKT_TONEMAP_WITHOUT_LUTS )
        uint lut = output.mEncoding == kDisplayEncodingPq ? output.mHdrLut : output.mSdrLut;
        if ( lut != kInvalidToneMapLut ) {
            return float4( Tonemap_Aces2( exposed, lut, output ), color.a );
        }
#endif
        type = kToneMapAgX;
    }

    if ( type == kToneMapGranTurismo ) {
        return float4( Tonemap_GranTurismo( exposed, output ), color.a );
    }

    float3 display;
    switch ( type ) {
        case kToneMapLinear:
            display = saturate( exposed );
            break;
        case kToneMapReinhard:
            display = Tonemap_Reinhard( exposed );
            break;
        case kToneMapUncharted2:
            display = Tonemap_Uncharted2( exposed );
            break;
        case kToneMapKhronosNeutral:
            display = Tonemap_KhronosNeutral( exposed );
            break;
        case kToneMapAgX:
        default:
            display = Tonemap_AgX( exposed );
            break;
    }

    return float4( EncodeDisplay( display, output ), color.a );
}
