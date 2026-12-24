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

// Turns a view's image into the two planes of an NV12 picture for a video encoder: luma at full
// resolution, chroma at half. The image holds sRGB-encoded colour, which the stream declares
// ( H.273 transfer 13 ), so only the matrix is applied: Rec. 709, limited range.
//
// https://www.itu.int/rec/R-REC-BT.709/en
// Chroma samples lie on the left luma sample of their pair and between their two rows, where
// decoders expect them unless the stream says otherwise ( H.264 annex E, figure E-1 ).

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) outputs;

// Mirrors VideoRecorder.cc's ConversionParameters.
struct Parameters {
    float2 mInverseSize;// 1 / the video's size
    uint mSource;
    uint mLuma;
    uint mChroma;
    uint mSampler;      // linear clamp
    uint2 mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const float kKr = 0.2126;
static const float kKb = 0.0722;

// Limited range: black at 16, white at 235; chroma centred on 128, 112 either way.
static const float kLumaScale = 219.0 / 255.0;
static const float kLumaOffset = 16.0 / 255.0;
static const float kChromaScale = 224.0 / 255.0;
static const float kChromaOffset = 128.0 / 255.0;

// A position in the video's pixels; beyond its edge, where whole macroblocks may reach, the edge repeats.
float3 SampleImage( float2 position ) {
    return saturate( textures[parameters.mSource].SampleLevel( samplers[parameters.mSampler], position * parameters.mInverseSize, 0.0 ).rgb );
}

float GetLuma( float3 color ) {
    return dot( color, float3( kKr, 1.0 - kKr - kKb, kKb ) );
}

// One chroma sample, and the four luma samples it covers.
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 pixel : SV_DispatchThreadID ) {
    const uint2 corner = pixel.xy * 2;

    for ( uint index = 0; index < 4; ++index ) {
        const uint2 position = corner + uint2( index & 1u, index >> 1 );
        const float luma = GetLuma( SampleImage( float2( position ) + 0.5 ) );
        outputs[parameters.mLuma][position] = kLumaOffset + kLumaScale * luma;
    }

    // Two taps between pixels weigh the left sample and its neighbours 1 : 2 : 1.
    const float3 color = 0.5 * ( SampleImage( float2( corner ) + float2( 0.0, 1.0 ) ) + SampleImage( float2( corner ) + float2( 1.0, 1.0 ) ) );
    const float luma = GetLuma( color );
    const float2 chroma = float2( ( color.b - luma ) / ( 2.0 * ( 1.0 - kKb ) ), ( color.r - luma ) / ( 2.0 * ( 1.0 - kKr ) ) );
    outputs[parameters.mChroma][pixel.xy] = float4( kChromaOffset + kChromaScale * chroma, 0.0, 0.0 );
}
