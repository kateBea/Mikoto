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

// What the weather is at a place, and what it does to surfaces: water in their pores, puddles in hollows with rings
// from drops, snow on top. One function for every surface, raster and path tracing alike.
//
// Lagarde, "Water drop 2b: Dynamic rain and its effects" and "Water drop 3b: Physically based wet surfaces", 2013.
// https://seblagarde.wordpress.com/2013/01/03/water-drop-2b-dynamic-rain-and-its-effects/
// https://seblagarde.wordpress.com/2013/04/14/water-drop-3b-physically-based-wet-surfaces/
// Nakamae and others, "A Lighting Model Aiming at Drive Simulators", SIGGRAPH 1990 ( wet ground ).

#pragma once

#include "../openpbr/OpenPbr_Parameters.slang"
#include "Memory_Helpers.slang"

static const uint kMaxWeatherZones = 8;
static const uint kShelterCascades = 2;
static const uint kNoWeatherTexture = 0xffffffffu;

// WeatherZoneRecord and WeatherFrame in WeatherModule.hh.
struct WeatherZoneRecord {
    float4x4 mWorldToBox;
    float4 mHalfSize;// w: metres inside its sides over which it takes over; below 0 it is everywhere
    float4 mFalling; // rain and snow in millimetres of water per hour
    float4 mGround;  // wetness, puddles, snow in metres
};

struct WeatherFrame {
    WeatherZoneRecord mZones[kMaxWeatherZones];
    float4x4 mShelter[kShelterCascades];// from the world into the maps, z along the falling drops
    float4 mShelterDepth;               // metres from the front to the back of each map; zw: metres a texel
    float4 mFall;                       // the way drops fall, w: metres per second
    float4 mTracks;                     // xz of the snow map's middle, half its width, its side in texels
    uint4 mTextures;                    // the two shelter maps, the snow map
    uint mZoneCount;
    uint mSampler;
    float mTime;
    uint mIsSheltering;                 // the maps are there
};

struct WeatherAt {
    float mRain;
    float mSnow;
    float mWetness;
    float mPuddles;
    float mSnowDepth;
};

/** What the weather changes about a surface. */
struct WeatheredSurface {
    float3 mColor;
    float mMetalness;
    float mRoughness;
    float3 mNormal;
    float mCover;// the share under water or snow, where nothing of the surface's own gloss shows
};

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) weatherTextures;
MKT_DECLARE_SAMPLERS weatherSamplers;

WeatherAt GetWeatherAt( WeatherFrame frame, float3 position ) {
    float2 falling = float2( 0.0 );
    float3 ground = float3( 0.0 );

    for ( uint index = 0; index < frame.mZoneCount; ++index ) {
        WeatherZoneRecord zone = frame.mZones[index];
        float share = 1.0;

        if ( zone.mHalfSize.w >= 0.0 ) {
            float3 inside = zone.mHalfSize.xyz - abs( mul( zone.mWorldToBox, float4( position, 1.0 ) ).xyz );
            float nearest = min( inside.x, min( inside.y, inside.z ) );
            share = saturate( zone.mHalfSize.w > 0.0 ? nearest / zone.mHalfSize.w : step( 0.0, nearest ) );
        }

        falling = lerp( falling, zone.mFalling.xy, share );
        ground = lerp( ground, zone.mGround.xyz, share );
    }

    WeatherAt weather;
    weather.mRain = falling.x;
    weather.mSnow = falling.y;
    weather.mWetness = ground.x;
    weather.mPuddles = ground.y;
    weather.mSnowDepth = ground.z;
    return weather;
}

// The share of the sky's drops that reach a point: 0 below a roof. Filtered over about a texel, so that the dry patch
// below a tree has soft edges.
float GetShelter( WeatherFrame frame, float3 position, float3 normal ) {
    if ( frame.mIsSheltering == 0 ) {
        return 1.0;
    }

    for ( uint cascade = 0; cascade < kShelterCascades; ++cascade ) {
        float texel = frame.mShelterDepth[2 + cascade];

        // A little towards where the drops come from, and off the wall.
        float4 place = mul( frame.mShelter[cascade], float4( position + normal * texel - frame.mFall.xyz * ( 0.05 + 2.0 * texel ), 1.0 ) );
        float2 uv = float2( place.x, -place.y ) * 0.5 + 0.5;

        if ( any( uv < 0.02 ) || any( uv > 0.98 ) ) {
            continue;
        }

        uint width;
        uint height;
        weatherTextures[frame.mTextures[cascade]].GetDimensions( width, height );
        float2 corner = uv * float2( width, height ) - 0.5;
        int2 first = int2( floor( corner ) );
        float2 f = corner - float2( first );
        float sum = 0.0;

        for ( uint index = 0; index < 4; ++index ) {
            int2 offset = int2( index & 1u, index >> 1u );
            float2 share = select( offset == 1, f, 1.0 - f );
            float roof = weatherTextures[frame.mTextures[cascade]].Load( int3( clamp( first + offset, int2( 0 ), int2( width, height ) - 1 ), 0 ) ).r;
            sum += place.z <= roof ? share.x * share.y : 0.0;
        }

        return sum;
    }

    return 1.0;
}

float WeatherHash( int2 cell, uint seed ) {
    uint3 v = uint3( uint2( cell ), seed ) * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    return float( v.x >> 8u ) / 16777216.0;
}

float WeatherNoise( float2 place, uint seed ) {
    int2 cell = int2( floor( place ) );
    float2 f = place - float2( cell );
    f = f * f * ( 3.0 - 2.0 * f );
    return lerp( lerp( WeatherHash( cell, seed ), WeatherHash( cell + int2( 1, 0 ), seed ), f.x ),
        lerp( WeatherHash( cell + int2( 0, 1 ), seed ), WeatherHash( cell + int2( 1, 1 ), seed ), f.x ), f.y );
}

// How high the ground is in small, from 0 to 1: puddles start in its hollows.
float GetHollowHeight( float2 place ) {
    return 0.5 * WeatherNoise( place * 0.35, 1u ) + 0.32 * WeatherNoise( place * 0.9, 2u ) + 0.18 * WeatherNoise( place * 2.7, 3u );
}

// The slope of the rings that drops leave on still water. Each cell of a grid gets a drop at a time and place of its
// own; more rain, more cells.
float2 GetRingSlope( float2 place, float time, float rain ) {
    static const float kCell = 0.22;     // metres
    static const float kLifetime = 0.9;  // seconds
    static const float kRingSpeed = 0.23;// metres per second, as short waves travel
    static const float kRingWidth = 0.02;
    float2 slope = float2( 0.0 );
    float filled = 1.0 - exp( -rain * 0.12 );

    for ( uint layer = 0; layer < 2; ++layer ) {
        float2 shifted = place / kCell + float( layer ) * float2( 0.37, 0.61 );
        int2 middle = int2( floor( shifted ) );

        for ( int y = -1; y <= 1; ++y ) {
            for ( int x = -1; x <= 1; ++x ) {
                int2 cell = middle + int2( x, y );
                float phase = WeatherHash( cell, 11u + layer );
                float life = time / kLifetime + phase;
                uint drop = uint( int( floor( life ) ) );

                if ( WeatherHash( cell, 101u + drop * 7u + layer ) > filled ) {
                    continue;
                }

                float2 centre = float2( cell ) + float2( WeatherHash( cell, 31u + drop ), WeatherHash( cell, 57u + drop ) );
                float2 offset = ( shifted - centre ) * kCell;
                float distance = length( offset );
                float age = frac( life ) * kLifetime;
                float ring = ( distance - age * kRingSpeed ) / kRingWidth;
                float fade = 1.0 - age / kLifetime;

                // The derivative of a short packet of waves, exp( -r^2 ) cos( 4 r ).
                float wave = -exp( -ring * ring ) * ( 2.0 * ring * cos( 4.0 * ring ) + 4.0 * sin( 4.0 * ring ) );
                slope += offset / max( distance, 1e-4 ) * wave * fade * fade * 0.07;
            }
        }
    }

    return slope;
}

// The snow on a point: less where something pressed it down ( WeatherTracks_Comp ), and the slope of that map.
float GetSnowDepth( WeatherFrame frame, float3 position, float depth, out float2 slope ) {
    slope = float2( 0.0 );

    if ( frame.mTextures.z == kNoWeatherTexture || depth <= 0.0 || any( abs( position.xz - frame.mTracks.xy ) > frame.mTracks.z * 0.96 ) ) {
        return depth;
    }

    // The map wraps around: a texel always stands for the same place in the world.
    float texel = 2.0 * frame.mTracks.z / frame.mTracks.w;
    float2 uv = position.xz / ( 2.0 * frame.mTracks.z );
    float4 around;
    SamplerState sampler = weatherSamplers[frame.mSampler];
    Texture2D<float4> tracks = weatherTextures[frame.mTextures.z];
    float step = 1.0 / frame.mTracks.w;
    around.x = tracks.SampleLevel( sampler, uv + float2( step, 0.0 ), 0.0 ).r;
    around.y = tracks.SampleLevel( sampler, uv - float2( step, 0.0 ), 0.0 ).r;
    around.z = tracks.SampleLevel( sampler, uv + float2( 0.0, step ), 0.0 ).r;
    around.w = tracks.SampleLevel( sampler, uv - float2( 0.0, step ), 0.0 ).r;

    // The map holds how high the snow's top may be, in the world.
    around = clamp( around - position.y, 0.0, depth );
    slope = float2( around.x - around.y, around.z - around.w ) / ( 2.0 * texel );
    return dot( around, float4( 0.25 ) );
}

static const float kNoPorosity = -1.0;       // the weather leaves the surface alone
static const float kAutomaticPorosity = 2.0; // from its roughness: smooth things don't soak

/** A surface as the weather leaves it. The footprint is about a pixel's size in metres. */
WeatheredSurface ApplyWeather( uint64_t address, WeatheredSurface surface, float3 position, float3 geometricNormal, float porosity, float footprint ) {
    surface.mCover = 0.0;

    if ( address == 0 || porosity < 0.0 ) {
        return surface;
    }

    WeatherFrame frame = LoadBufferValue<WeatherFrame>( address, 0 );
    WeatherAt weather = GetWeatherAt( frame, position );

    if ( weather.mWetness <= 0.0 && weather.mPuddles <= 0.0 && weather.mSnowDepth <= 0.0 ) {
        return surface;
    }

    float shelter = GetShelter( frame, position, geometricNormal );

    if ( shelter <= 0.0 ) {
        return surface;
    }

    // Undersides stay dry; walls get what the wind carries, and what runs down.
    float facing = dot( surface.mNormal, -frame.mFall.xyz );
    float wetness = weather.mWetness * shelter * smoothstep( -0.35, 0.25, facing );
    float wall = 1.0 - smoothstep( 0.3, 0.8, abs( geometricNormal.y ) );

    if ( wall > 0.0 ) {
        float along = position.x * geometricNormal.z - position.z * geometricNormal.x;
        wetness *= lerp( 1.0, 0.55 + 0.6 * WeatherNoise( float2( along * 3.0, position.y * 0.25 + 0.05 * frame.mTime ), 5u ), wall );
        wetness = saturate( wetness );
    }

    // Water fills the pores: light that gets in is lost, and the film on top is smooth.
    float pores = porosity <= 1.0 ? porosity : saturate( ( surface.mRoughness - 0.4 ) / 0.5 );
    float darkening = lerp( 1.0, 0.35, ( 1.0 - surface.mMetalness ) * pores );
    surface.mColor *= lerp( 1.0, darkening, wetness );
    surface.mRoughness = lerp( surface.mRoughness, surface.mRoughness * lerp( 0.7, 0.35, pores ), wetness );

    // Puddles, on what is level.
    float level = smoothstep( 0.94, 0.985, geometricNormal.y ) * smoothstep( 0.75, 0.95, surface.mNormal.y );
    float height = GetHollowHeight( position.xz ) + 0.12 * ( 1.0 - surface.mNormal.y );
    float water = level * shelter * smoothstep( -0.04, 0.06, lerp( 0.12, 0.88, weather.mPuddles ) - height ) * saturate( weather.mPuddles * 20.0 );

    if ( water > 0.0 ) {
        float2 slope = float2( 0.0 );
        float seen = saturate( 1.0 - footprint / 0.03 );

        if ( weather.mRain > 0.0 && seen > 0.0 ) {
            slope = GetRingSlope( position.xz, frame.mTime, weather.mRain * shelter ) * seen;
        }

        // Far away the rings are smaller than a pixel: they only blur what the water mirrors.
        float ringBlur = 0.12 * saturate( weather.mRain / 20.0 ) * ( 1.0 - seen );
        float3 still = normalize( float3( -slope.x, 1.0, -slope.y ) );
        surface.mColor = lerp( surface.mColor, surface.mColor * 0.6, water );
        surface.mMetalness *= 1.0 - water;
        surface.mRoughness = lerp( surface.mRoughness, 0.03 + ringBlur, water );
        surface.mNormal = normalize( lerp( surface.mNormal, still, water ) );
        surface.mCover = water;
    }

    // Snow lies where it isn't too steep, and first in the hollows.
    float2 trackSlope;
    float depth = GetSnowDepth( frame, position, weather.mSnowDepth, trackSlope ) * shelter;

    if ( depth > 0.0 ) {
        float grain = WeatherNoise( position.xz * 1.7 + position.y, 6u );
        float hold = smoothstep( 0.25, 0.65, surface.mNormal.y + 0.25 * ( grain - 0.5 ) );
        float cover = hold * smoothstep( 0.0, 0.03 + 0.05 * grain, depth );

        if ( cover > 0.0 ) {
            // Deep snow rounds off what is below it; tracks have edges.
            float smoothness = saturate( depth / 0.15 );
            float2 bumps = float2( WeatherNoise( position.xz * 6.0, 7u ), WeatherNoise( position.xz * 6.0, 8u ) ) - 0.5;
            float3 top = normalize( float3( -trackSlope.x, 1.0, -trackSlope.y ) + float3( bumps.x, 0.0, bumps.y ) * 0.15 );
            float3 normal = normalize( lerp( surface.mNormal, normalize( lerp( geometricNormal, top, 0.6 ) ), 0.4 + 0.6 * smoothness ) );

            // Warren and Wiscombe 1980: fresh snow gives back nearly all light, a little less of the red.
            surface.mColor = lerp( surface.mColor, float3( 0.89, 0.91, 0.94 ), cover );
            surface.mMetalness *= 1.0 - cover;
            surface.mRoughness = lerp( surface.mRoughness, 0.65, cover );
            surface.mNormal = normalize( lerp( surface.mNormal, normal, cover ) );
            surface.mCover = max( surface.mCover, cover );
        }
    }

    return surface;
}

// About how large a pixel is on something at this distance. Good enough to fade detail.
float GetWeatherFootprint( float distance ) {
    return distance * 0.0012;
}

/** The same for an OpenPBR surface: under water and snow its own coat, fuzz and glow from inside don't show. */
void ApplyWeather( uint64_t address, inout OpenPbrPoint material, inout float3 normal, float3 position, float3 geometricNormal, float porosity, float footprint ) {
    // Glass is left to the drops on it.
    if ( address == 0 || porosity < 0.0 || material.mTransmissionWeight > 0.0 ) {
        return;
    }

    WeatheredSurface surface;
    surface.mColor = material.mBaseColor;
    surface.mMetalness = material.mMetalness;
    surface.mRoughness = material.mSpecularRoughness;
    surface.mNormal = normal;
    surface.mCover = 0.0;
    surface = ApplyWeather( address, surface, position, geometricNormal, porosity, footprint );

    material.mBaseColor = surface.mColor;
    material.mMetalness = surface.mMetalness;
    material.mSpecularRoughness = surface.mRoughness;
    float shown = 1.0 - surface.mCover;
    material.mCoatWeight *= shown;
    material.mFuzzWeight *= shown;
    material.mSubsurfaceWeight *= shown;
    material.mSpecularAnisotropy *= shown;
    normal = surface.mNormal;
}
