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

// Temporal anti-aliasing: the picture blended with the ones before it, each drawn with the film shifted by
// a part of a pixel ( renderer/TemporalModule ).
//
//   1. this frame's 3 x 3 pixels, weighed by how far their samples lie from this pixel's center
//   2. the motion of the nearest surface among them, so an edge moves with its object
//   3. the last picture there, read with a Catmull-Rom filter: a plain one blurs a little every frame
//   4. what doesn't fit the spread of the 3 x 3 pixels is pulled into it
//   5. a running mean: a pixel's history counts as so many frames, fewer after it had to be pulled
//
// Yang, Liu and Salvi, "A Survey of Temporal Antialiasing Techniques", 2020.
// https://research.nvidia.com/labs/rtr/publication/yang2020survey
// Jimenez, "Dynamic Temporal Antialiasing and Upsampling in Call of Duty", 2017 ( the filter's five reads ).
// https://www.activision.com/cdn/research/Dynamic_Temporal_Antialiasing_and_Upsampling_in_Call_of_Duty_v4.pdf

#include "base/Temporal_Helpers.slang"

struct ResolveParameters {
    Pointer mFrame;
    uint mColor;
    uint mOpaqueColor;// before glass, particles and water
    uint mMotion;
    uint mDistance;
    uint mPreviousDistance;
    uint mHistory;
    uint mOutput;
    uint mSampler;
};
MKT_DECLARE_PUSH_CONSTANT( ResolveParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;
MKT_DECLARE_SAMPLERS samplers;

// A Gaussian as wide as a Blackman-Harris window of 3.3 pixels: exp( -k d^2 ).
static const float kSampleSharpness = 2.29;

// A history is worth this many frames at most: few where things move, many where nothing does.
static const float kMovingFrames = 8.0;
static const float kStillFrames = 32.0;
static const float kFramesUnderEffects = 3.0;
static const float kMovingPixels = 0.25;// a frame; from here on a pixel moves
static const float kEffectScale = 4.0;

// How far from their mean the neighbors' colors may be trusted, in standard deviations.
static const float kMovingSpread = 1.0;
static const float kStillSpread = 1.5;

// Something nearer stood here when all four last distances are closer than this share of the surface's.
static const float kUncoveredShare = 0.92;

// What a history that was pulled by n spreads keeps of its worth.
static const float kTrustAtSpread = 1.15;
static const float kTrustPerSpread = 0.12;
static const float kSmallestTrust = 0.3;
static const float kSmallestDeviation = 1e-4;
static const float kSmallestWeight = 0.02;

float3 LoadSeenColor( uint texture, int2 pixel, float exposure ) {
    return ToYCoCg( CompressColor( textures[texture].Load( int3( pixel, 0 ) ).rgb, exposure ) );
}

float3 ReadHistory( float2 uv, float exposure ) {
    return CompressColor( textures[parameters.mHistory].SampleLevel( samplers[parameters.mSampler], uv, 0 ).rgb, exposure );
}

// Catmull-Rom over 4 x 4 texels in five filtered reads: the corners, worth little, are left out.
float3 SampleHistory( float2 uv, float2 size, float exposure ) {
    float2 position = uv * size;
    float2 center = floor( position - 0.5 ) + 0.5;
    float2 f = position - center;

    float2 w0 = f * ( -0.5 + f * ( 1.0 - 0.5 * f ) );
    float2 w1 = 1.0 + f * f * ( -2.5 + 1.5 * f );
    float2 w2 = f * ( 0.5 + f * ( 2.0 - 1.5 * f ) );
    float2 w3 = f * f * ( -0.5 + 0.5 * f );
    float2 w12 = w1 + w2;

    float2 middle = ( center + w2 / w12 ) / size;
    float2 before = ( center - 1.0 ) / size;
    float2 after = ( center + 2.0 ) / size;

    float3 sum = ReadHistory( middle, exposure ) * w12.x * w12.y;
    sum += ReadHistory( float2( middle.x, before.y ), exposure ) * w12.x * w0.y;
    sum += ReadHistory( float2( middle.x, after.y ), exposure ) * w12.x * w3.y;
    sum += ReadHistory( float2( before.x, middle.y ), exposure ) * w0.x * w12.y;
    sum += ReadHistory( float2( after.x, middle.y ), exposure ) * w3.x * w12.y;

    float weight = w12.x * w12.y + w12.x * ( w0.y + w3.y ) + w12.y * ( w0.x + w3.x );
    return max( sum / weight, 0.0 );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    TemporalFrame frame = LoadBufferValue<TemporalFrame>( parameters.mFrame, 0 );
    uint2 texel = thread.xy;
    if ( any( texel >= frame.mHistorySize ) ) {
        return;
    }

    // Places are in this picture's pixels; the kept picture may be finer.
    float2 size = float2( frame.mSize );
    float scale = float( frame.mHistorySize.x ) / size.x;
    float2 position = ( float2( texel ) + 0.5 ) / scale;
    int2 last = int2( frame.mSize ) - 1;
    int2 closest = clamp( int2( floor( position + frame.mFilmShift ) ), int2( 0 ), last );

    float3 current = float3( 0.0 );
    float currentWeight = 0.0;
    float closestWeight = 0.0;
    float3 sum = float3( 0.0 );
    float3 squares = float3( 0.0 );
    float nearest = kTemporalSkyDistance;
    int2 nearestPixel = closest;

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            int2 pixel = clamp( closest + int2( x, y ), int2( 0 ), last );
            float3 color = LoadSeenColor( parameters.mColor, pixel, frame.mExposure );

            float2 offset = ( float2( pixel ) + 0.5 - frame.mFilmShift - position ) * scale;
            float weight = exp( -kSampleSharpness * dot( offset, offset ) );
            current += color * weight;
            currentWeight += weight;
            closestWeight = max( closestWeight, weight );

            sum += color;
            squares += color * color;

            float distance = GetTemporalDistance( textures[parameters.mDistance].Load( int3( pixel, 0 ) ).r );
            if ( distance < nearest ) {
                nearest = distance;
                nearestPixel = pixel;
            }
        }
    }

    float3 mean = sum / 9.0;
    float3 deviation = sqrt( max( squares / 9.0 - mean * mean, 0.0 ) );
    // Nothing of this frame lies near enough: the closest pixel stands in, and counts for little.
    current = currentWeight > kSmallestWeight ? current / currentWeight : LoadSeenColor( parameters.mColor, closest, frame.mExposure );
    float worth = scale > 1.0 ? clamp( closestWeight, kSmallestWeight, 1.0 ) : 1.0;

    float4 motion = textures[parameters.mMotion].Load( int3( nearestPixel, 0 ) );
    float2 previousUv = position / size + motion.xy;

    bool isKnown = frame.mHasHistory != 0 && all( previousUv >= 0.0 ) && all( previousUv <= 1.0 );
    if ( isKnown ) {
        float4 distances = textures[parameters.mPreviousDistance].GatherRed( samplers[parameters.mSampler], previousUv );
        float farthest = max( max( GetTemporalDistance( distances.x ), GetTemporalDistance( distances.y ) ),
            max( GetTemporalDistance( distances.z ), GetTemporalDistance( distances.w ) ) );
        isKnown = farthest >= GetTemporalDistance( motion.z ) * kUncoveredShare;
    }

    if ( !isKnown ) {
        images[parameters.mOutput][texel] = float4( ExpandColor( FromYCoCg( current ), frame.mExposure ), 1.0 );
        return;
    }

    float movement = saturate( length( motion.xy * size ) / kMovingPixels );
    float mostFrames = lerp( kStillFrames, kMovingFrames, movement );
    float spread = lerp( kStillSpread, kMovingSpread, movement );

    // Glass, particles and water move on their own: where they change the picture, the past counts less.
    if ( frame.mHasOpaqueColor != 0 ) {
        float3 difference = abs( LoadSeenColor( parameters.mOpaqueColor, closest, frame.mExposure ) -
            LoadSeenColor( parameters.mColor, closest, frame.mExposure ) );
        mostFrames = lerp( mostFrames, min( mostFrames, kFramesUnderEffects ), saturate( GetLargestChannel( difference ) * kEffectScale ) );
    }

    float3 history = ToYCoCg( SampleHistory( previousUv, float2( frame.mHistorySize ), frame.mExposure ) );
    float frames = textures[parameters.mHistory].SampleLevel( samplers[parameters.mSampler], previousUv, 0 ).a;

    float3 away = history - mean;
    float3 units = abs( away ) / max( deviation * spread, kSmallestDeviation );
    float excess = GetLargestChannel( units );
    history = mean + away / max( excess, 1.0 );

    float trust = excess > 1.0 ? clamp( kTrustAtSpread - kTrustPerSpread * ( excess - 1.0 ), kSmallestTrust, 1.0 ) : 1.0;
    float count = min( max( frames * trust, worth ) + worth, mostFrames );
    float3 result = lerp( history, current, worth / count );

    images[parameters.mOutput][texel] = float4( ExpandColor( FromYCoCg( result ), frame.mExposure ), count );
}
