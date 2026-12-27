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

// Motion blur: the streaks ( base/MotionBlur_Helpers.slang ).

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/MotionBlur_Helpers.slang"
#include "base/Temporal_Helpers.slang"

struct MotionBlurParameters {
    uint2 mSize;
    uint mColor;
    uint mMotion;// TemporalModuleInfo::mMotion
    uint mTiles;
    uint mOutput;
    float mShutter;
};
MKT_DECLARE_PUSH_CONSTANT( MotionBlurParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

static const int kSamples = 15;

// Surfaces this close to each other, as a share of their distance, count as one.
static const float kDepthTolerance = 0.02;

// Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare", SIGGRAPH 2014.
float GetNoise( float2 pixel ) {
    return frac( 52.9829189 * frac( dot( pixel, float2( 0.06711056, 0.00583715 ) ) ) );
}

// How sure it is that a lies in front of b.
float GetFrontness( float a, float b ) {
    return saturate( 1.0 + ( b - a ) / ( kDepthTolerance * min( a, b ) ) );
}

float GetCone( float distance, float reach ) {
    return saturate( 1.0 - distance / max( reach, 1e-3 ) );
}

float GetCylinder( float distance, float reach ) {
    return 1.0 - smoothstep( 0.95 * reach, 1.05 * reach + 1e-3, distance );
}

// The longest streak of the tiles around. The pixel is moved a little, or the tiles' borders show.
float2 GetLongestStreak( int2 pixel, float noise ) {
    int2 tiles = ( int2( parameters.mSize ) + kMotionBlurTile - 1 ) / kMotionBlurTile;
    int2 shift = int2( ( noise - 0.5 ) * float( kMotionBlurTile / 2 ) );
    int2 tile = clamp( pixel + shift, int2( 0 ), int2( parameters.mSize ) - 1 ) / kMotionBlurTile;
    float2 longest = float2( 0.0 );

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            float2 streak = textures[parameters.mTiles].Load( int3( clamp( tile + int2( x, y ), int2( 0 ), tiles - 1 ), 0 ) ).xy;
            longest = dot( streak, streak ) > dot( longest, longest ) ? streak : longest;
        }
    }

    return longest;
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= parameters.mSize ) ) {
        return;
    }

    int2 pixel = int2( thread.xy );
    int2 last = int2( parameters.mSize ) - 1;
    float2 size = float2( parameters.mSize );
    float4 color = textures[parameters.mColor].Load( int3( pixel, 0 ) );
    float noise = GetNoise( float2( pixel ) );
    float2 longest = GetLongestStreak( pixel, noise );

    if ( length( longest ) < kSmallestMotion ) {
        images[parameters.mOutput][pixel] = color;
        return;
    }

    float4 motion = textures[parameters.mMotion].Load( int3( pixel, 0 ) );
    float distance = GetTemporalDistance( motion.z );
    float reach = max( length( GetStreak( motion.xy, size, parameters.mShutter ) ), kSmallestMotion );

    float weights = 1.0 / reach;
    float3 sum = color.rgb * weights;

    for ( int index = 0; index < kSamples; ++index ) {
        if ( index == kSamples / 2 ) {
            continue;
        }

        float along = lerp( -1.0, 1.0, ( float( index ) + noise ) / float( kSamples ) );
        int2 other = clamp( pixel + int2( round( longest * along ) ), int2( 0 ), last );
        float4 otherMotion = textures[parameters.mMotion].Load( int3( other, 0 ) );
        float otherDistance = GetTemporalDistance( otherMotion.z );
        float otherReach = max( length( GetStreak( otherMotion.xy, size, parameters.mShutter ) ), kSmallestMotion );
        float apart = length( float2( other - pixel ) );

        // It sweeps over this pixel, this pixel sweeps away and lets it show, or both blur into each other.
        float weight = GetFrontness( otherDistance, distance ) * GetCone( apart, otherReach ) +
                       GetFrontness( distance, otherDistance ) * GetCone( apart, reach ) +
                       2.0 * GetCylinder( apart, otherReach ) * GetCylinder( apart, reach );
        weights += weight;
        sum += textures[parameters.mColor].Load( int3( other, 0 ) ).rgb * weight;
    }

    images[parameters.mOutput][pixel] = float4( sum / weights, color.a );
}
