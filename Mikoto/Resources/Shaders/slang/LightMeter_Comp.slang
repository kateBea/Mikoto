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

// The editor's light meter ( LightMeterModule ): how bright the picture is at a point, how much light
// falls on the surface there, and how many pixels there are of each brightness.

#include "base/Base.slang"
#include "base/Luminance.slang"
#include "base/Memory_Helpers.slang"

static const uint kStagePoint = 0;    // clears the counts, too
static const uint kStageHistogram = 1;

// Matches renderer::LightMeterReading: nits, lux, then the counts.
static const uint kBins = 96;
static const uint kFirstBinOffset = 2 * sizeof( uint );
static const float kFirstEv = -6.0;
static const float kBinsPerStop = 4.0;

// Log2 nits to EV100 ( ISO 2720 ).
static const float kEvOfOneNit = 3.0;

static const uint kSamples = 32;
static const float kGoldenAngle = 2.39996323;

// One pixel in sixteen is counted.
static const uint kStride = 4;

// Below this a surface is too dark or too shiny to say what falls on it.
static const float kSmallestAlbedo = 0.03;
static const float kPi = 3.14159265;

struct Parameters {
    Pointer mOutput;
    float2 mPoint;    // 0..1 across the picture, from the top left
    float mRadius;    // a share of the picture's height
    float mToNits;    // from the renderer's light
    uint mSource;
    uint mBaseColor;  // kInvalidImage without one
    uint mStage;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;

static const uint kInvalidImage = 0xffffffffu;

float GetNits( int2 pixel ) {
    float3 color = max( textures[parameters.mSource].Load( int3( pixel, 0 ) ).rgb, 0.0 );
    return GetLuminance( color ) * parameters.mToNits;
}

void MeasurePoint( int2 size ) {
    float nits = 0.0;
    float lux = 0.0;
    uint matte = 0;

    for ( uint index = 0; index < kSamples; ++index ) {
        // Vogel's spiral: every sample stands for the same area.
        float radius = sqrt( ( float( index ) + 0.5 ) / float( kSamples ) ) * parameters.mRadius * float( size.y );
        float angle = float( index ) * kGoldenAngle;
        float2 place = parameters.mPoint * float2( size ) + radius * float2( cos( angle ), sin( angle ) );
        int2 pixel = clamp( int2( place ), int2( 0 ), size - 1 );
        float light = GetNits( pixel );
        nits += light;

        if ( parameters.mBaseColor != kInvalidImage ) {
            float albedo = GetLuminance( textures[parameters.mBaseColor].Load( int3( pixel, 0 ) ).rgb );

            // A matte surface sends the light it gets into all directions alike: L = E * albedo / pi.
            if ( albedo > kSmallestAlbedo ) {
                lux += light * kPi / albedo;
                ++matte;
            }
        }
    }

    StoreBufferValue( parameters.mOutput, 0, nits / float( kSamples ) );
    StoreBufferValue( parameters.mOutput, 1, matte * 2 > kSamples ? lux / float( matte ) : 0.0 );

    for ( uint bin = 0; bin < kBins; ++bin ) {
        StoreBufferValue( parameters.mOutput + kFirstBinOffset, bin, 0u );
    }
}

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint width;
    uint height;
    textures[parameters.mSource].GetDimensions( width, height );

    if ( parameters.mStage == kStagePoint ) {
        if ( all( thread.xy == 0 ) ) {
            MeasurePoint( int2( width, height ) );
        }

        return;
    }

    uint2 pixel = thread.xy * kStride;

    if ( pixel.x >= width || pixel.y >= height ) {
        return;
    }

    float ev = log2( max( GetNits( int2( pixel ) ), 1e-12 ) ) + kEvOfOneNit;
    uint bin = uint( clamp( ( ev - kFirstEv ) * kBinsPerStop, 0.0, float( kBins - 1 ) ) );
    InterlockedAddBufferUint( parameters.mOutput, kFirstBinOffset + bin * sizeof( uint ), 1u );
}
