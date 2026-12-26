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

// What the air does between the camera and a point: the atmosphere's haze, and fog, smoke and rain. One answer
// for walls, glass, clouds, water, sparks and text, so that all of them agree:
//
//   L = L_surface T + L_air
//
// Haze alone comes from the atmosphere's own volume. With fog in the scene both are added up in the fog's
// camera-aligned grid ( FogIntegrate_Comp ), so mist in a valley and the haze in front of a mountain mix in
// the right order.
//
// Wronski, "Volumetric Fog", SIGGRAPH 2014.
// https://bartwronski.com/wp-content/uploads/2014/08/bwronski_volumetric_fog_siggraph2014.pdf
// Bauer, "Creating the Atmospheric World of Red Dead Redemption 2", SIGGRAPH 2019.
// https://advances.realtimerendering.com/s2019/index.htm

#pragma once

#include "Atmosphere_Helpers.slang"
#include "Camera_Helpers.slang"
#include "Memory_Helpers.slang"

// AirFrame in AirModule.hh.
struct AirFrame {
    uint4 mGrid;         // cells across, down and in depth; how many of those lie in the near part
    float4 mRange;       // where the near part ends, and the whole grid, in metres
    uint64_t mAtmosphere;// 0 without haze
    uint mHazeRadiance;
    uint mHazeTransmittance;
    uint mHazeSampler;
    uint mFogRadiance;
    uint mFogTransmittance;
    uint mSampler;
    uint mHasFog;
    uint mShafts;        // sharp light shafts at half resolution, or kNoAirTexture
    uint mSmoke;         // light and transmittance of smoke at half resolution, or kNoAirTexture
    uint mSmokeRange;    // from where to where it stands
};

struct AirLight {
    float3 mRadiance;
    float3 mTransmittance;
};

static const uint kNoAirTexture = 0xffffffffu;
static const float kAirMinimumTransmittance = 1e-6;

MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) airVolumes;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) airImages;
MKT_DECLARE_SAMPLERS airSamplers;

AirLight GetClearAir() {
    AirLight air;
    air.mRadiance = float3( 0.0 );
    air.mTransmittance = float3( 1.0 );
    return air;
}

float3 ApplyAir( AirLight air, float3 radiance ) {
    return radiance * air.mTransmittance + air.mRadiance;
}

// The grid's slices, with s slices in its near part of n and N in all, near range R and far range F:
//
//   s <= n:  d = R ( s / n )^2                                  fine at the camera
//   s > n:   d = R ( F / R )^( ( s - n ) / ( N - n ) )          to the horizon in a few
float GetFogSliceDistance( AirFrame frame, float slice ) {
    float nearSlices = float( frame.mGrid.w );

    if ( slice <= nearSlices ) {
        float t = slice / nearSlices;
        return frame.mRange.x * t * t;
    }

    return frame.mRange.x * pow( frame.mRange.y / frame.mRange.x, ( slice - nearSlices ) / ( float( frame.mGrid.z ) - nearSlices ) );
}

float GetFogSlice( AirFrame frame, float distance ) {
    float nearSlices = float( frame.mGrid.w );

    if ( distance <= frame.mRange.x ) {
        return sqrt( max( distance, 0.0 ) / frame.mRange.x ) * nearSlices;
    }

    float share = log( distance / frame.mRange.x ) / log( frame.mRange.y / frame.mRange.x );
    return min( nearSlices + share * ( float( frame.mGrid.z ) - nearSlices ), float( frame.mGrid.z ) );
}

// The atmosphere's haze up to a distance in metres. A camera far above the air only meets it further on.
AirLight GetHaze( AirFrame frame, CameraInfo camera, float2 uv, float distance ) {
    AirLight air = GetClearAir();

    if ( frame.mAtmosphere == 0 ) {
        return air;
    }

    AtmosphereData atmosphere = LoadBufferValue<AtmosphereData>( frame.mAtmosphere, 0 );
    float travelled = distance * atmosphere.mRadii.z;

    if ( atmosphere.mView.x > atmosphere.mRadii.y - atmosphere.mRadii.x ) {
        CameraRay ray = GetCameraRay( camera, uv );
        float2 hits;

        if ( !AtmosSphereInterval( AtmosPlanetPosition( atmosphere, ray.mOrigin ), ray.mDirection, atmosphere.mRadii.y, hits ) || hits.x < 0.0 ) {
            return air;
        }

        travelled -= hits.x;
    }

    if ( travelled <= 0.0 ) {
        return air;
    }

    // Slices are spaced by the square root of the distance.
    float slice = sqrt( saturate( travelled / atmosphere.mGround.w ) ) * float( kAtmosHazeLastSlice );
    float3 coordinates = float3( uv, ( slice + 0.5 ) / float( kAtmosHazeSize ) );
    SamplerState sampler = airSamplers[frame.mHazeSampler];
    air.mRadiance = airVolumes[frame.mHazeRadiance].SampleLevel( sampler, coordinates, 0.0 ).rgb;
    air.mTransmittance = airVolumes[frame.mHazeTransmittance].SampleLevel( sampler, coordinates, 0.0 ).rgb;

    // The first step is linear in distance, not in its root, or haze would stand right in front of the camera.
    if ( slice < 1.0 ) {
        air.mRadiance *= slice;
        air.mTransmittance = lerp( float3( 1.0 ), air.mTransmittance, slice );
    }

    return air;
}

// Fog and haze up to a distance inside the grid. Its slices hold both summed up to their far side; inside a
// cell with transmittance r = T_b / T_a, a homogeneous medium gives, a fraction f of the way through,
//
//   T( d ) = T_a r^f
//   L( d ) = L_a + ( L_b - L_a ) ( 1 - r^f ) / ( 1 - r )     ( -> f as r -> 1 )
//
// so surfaces near the camera never see opacity interpolated linearly.
AirLight ReadFog( AirFrame frame, float2 uv, float distance ) {
    float slice = GetFogSlice( frame, distance );
    uint cell = min( uint( slice ), frame.mGrid.z - 1 );
    float start = GetFogSliceDistance( frame, float( cell ) );
    float end = GetFogSliceDistance( frame, float( cell ) + 1.0 );
    float fraction = saturate( ( distance - start ) / ( end - start ) );

    SamplerState sampler = airSamplers[frame.mSampler];
    Texture3D<float4> radiance = airVolumes[frame.mFogRadiance];
    Texture3D<float4> transmittance = airVolumes[frame.mFogTransmittance];
    float3 before = float3( uv, ( float( cell ) - 0.5 ) / float( frame.mGrid.z ) );
    float3 behind = float3( uv, ( float( cell ) + 0.5 ) / float( frame.mGrid.z ) );

    float3 a = cell == 0 ? float3( 0.0 ) : radiance.SampleLevel( sampler, before, 0.0 ).rgb;
    float3 ta = cell == 0 ? float3( 1.0 ) : transmittance.SampleLevel( sampler, before, 0.0 ).rgb;
    float3 b = radiance.SampleLevel( sampler, behind, 0.0 ).rgb;
    float3 tb = transmittance.SampleLevel( sampler, behind, 0.0 ).rgb;

    float3 ratio = saturate( tb / max( ta, 1e-30 ) );
    float3 partial = fraction <= 0.0 ? float3( 1.0 ) : pow( ratio, fraction );
    float3 factor = select( ratio > 0.9999, float3( fraction ), ( 1.0 - partial ) / max( 1.0 - ratio, 1e-6 ) );

    AirLight air;
    air.mRadiance = a + ( b - a ) * factor;
    air.mTransmittance = ta * partial;
    return air;
}

// Haze and fog.
AirLight GetAirWithoutSmoke( AirFrame frame, CameraInfo camera, float2 uv, float distance ) {
    if ( frame.mHasFog == 0 ) {
        return GetHaze( frame, camera, uv, distance );
    }

    AirLight air = ReadFog( frame, uv, min( distance, frame.mRange.y ) );

    if ( distance <= frame.mRange.y || frame.mAtmosphere == 0 ) {
        return air;
    }

    // Behind the grid the haze goes on alone.
    AirLight start = GetHaze( frame, camera, uv, frame.mRange.y );
    AirLight end = GetHaze( frame, camera, uv, distance );
    float3 left = 1.0 / max( start.mTransmittance, kAirMinimumTransmittance );
    air.mRadiance += air.mTransmittance * max( end.mRadiance - start.mRadiance, 0.0 ) * left;
    air.mTransmittance *= saturate( end.mTransmittance * left );
    return air;
}

/** The smoke a pixel looks through, as one layer. */
struct SmokeLayer {
    float3 mRadiance;// what reaches the camera from it, through the air in front
    float mTransmittance;
    float mNear;
    float mFar;
};

// Pixels without smoke don't know where it stands: those with more of it count for more there.
bool ReadSmoke( AirFrame frame, float2 uv, out SmokeLayer layer ) {
    layer = ( SmokeLayer )0;
    layer.mTransmittance = 1.0;

    if ( frame.mSmoke == kNoAirTexture ) {
        return false;
    }

    uint width;
    uint height;
    airImages[frame.mSmoke].GetDimensions( width, height );
    float2 position = uv * float2( width, height ) - 0.5;
    int2 corner = int2( floor( position ) );
    float2 f = position - float2( corner );
    float4 light = float4( 0.0 );
    float3 range = float3( 0.0 );

    for ( uint index = 0; index < 4; ++index ) {
        int2 offset = int2( index & 1u, index >> 1u );
        int3 texel = int3( clamp( corner + offset, int2( 0 ), int2( width, height ) - 1 ), 0 );
        float2 share = select( offset == 1, f, 1.0 - f );
        float weight = share.x * share.y;
        float4 smoke = airImages[frame.mSmoke].Load( texel );
        light += weight * smoke;
        range += weight * ( 1.0 - smoke.a ) * float3( airImages[frame.mSmokeRange].Load( texel ).xy, 1.0 );
    }

    if ( range.z <= 0.0 ) {
        return false;
    }

    layer.mRadiance = light.rgb;
    layer.mTransmittance = light.a;
    layer.mNear = range.x / range.z;
    layer.mFar = range.y / range.z;
    return true;
}

// Puts smoke into the air up to a distance. The layer is even: a fraction f of the way through it lets T^f
// past and has given L ( 1 - T^f ) / ( 1 - T ). What the air adds behind the smoke is seen through it.
AirLight AddSmoke( AirFrame frame, CameraInfo camera, float2 uv, float distance, AirLight air ) {
    SmokeLayer layer;

    if ( !ReadSmoke( frame, uv, layer ) || distance <= layer.mNear ) {
        return air;
    }

    float fraction = saturate( ( distance - layer.mNear ) / max( layer.mFar - layer.mNear, 1e-3 ) );
    float transmittance = pow( layer.mTransmittance, fraction );
    float share = layer.mTransmittance > 0.999 ? fraction : ( 1.0 - transmittance ) / ( 1.0 - layer.mTransmittance );
    AirLight before = GetAirWithoutSmoke( frame, camera, uv, layer.mNear + 0.5 * fraction * ( layer.mFar - layer.mNear ) );
    air.mRadiance = before.mRadiance + layer.mRadiance * share + transmittance * max( air.mRadiance - before.mRadiance, 0.0 );
    air.mTransmittance *= transmittance;
    return air;
}

// The air between the camera and a point this far along the pixel's ray.
AirLight GetAirLight( uint64_t address, CameraInfo camera, float2 uv, float distance ) {
    if ( address == 0 ) {
        return GetClearAir();
    }

    AirFrame frame = LoadBufferValue<AirFrame>( address, 0 );
    return AddSmoke( frame, camera, uv, distance, GetAirWithoutSmoke( frame, camera, uv, distance ) );
}

// The air between the camera and a point in the world.
AirLight GetAirLight( CameraInfo camera, float2 uv, float3 world ) {
    if ( camera.mAir == 0 ) {
        return GetClearAir();
    }

    // Orthographic rays start in the plane through the camera.
    float3 offset = world - camera.mViewPosition.xyz;
    float distance = camera.mProjection[3][3] != 0.0 ? abs( mul( ( float3x3 )camera.mViewMatrix, offset ).z ) : length( offset );
    return GetAirLight( camera.mAir, camera, uv, distance );
}

// The sky behind the fog. Its picture holds all haze up to space already: only what lies behind the grid
// counts, seen through the grid.
float3 ApplyAirToSky( uint64_t address, CameraInfo camera, float2 uv, float3 sky, bool holdsHaze ) {
    if ( address == 0 ) {
        return sky;
    }

    AirFrame frame = LoadBufferValue<AirFrame>( address, 0 );

    if ( frame.mHasFog != 0 ) {
        AirLight air = ReadFog( frame, uv, frame.mRange.y );

        if ( holdsHaze ) {
            AirLight haze = GetHaze( frame, camera, uv, frame.mRange.y );
            sky = max( sky - haze.mRadiance, 0.0 ) / max( haze.mTransmittance, kAirMinimumTransmittance );
        }

        sky = ApplyAir( air, sky );
    }

    SmokeLayer layer;

    if ( ReadSmoke( frame, uv, layer ) ) {
        AirLight before = GetAirWithoutSmoke( frame, camera, uv, 0.5 * ( layer.mNear + layer.mFar ) );
        sky = before.mRadiance + layer.mRadiance + layer.mTransmittance * max( sky - before.mRadiance, 0.0 );
    }

    return sky;
}

// How much brighter or darker sharp shafts are than the grid's soft ones ( FogShafts_Comp ), filtered over
// the pattern of its noise, from pixels at about the same distance.
static const int kShaftFilterSide = 4;
static const float kShaftDistanceTolerance = 0.1;

float3 GetLightShafts( uint64_t address, float2 uv, float distance ) {
    if ( address == 0 ) {
        return float3( 0.0 );
    }

    AirFrame frame = LoadBufferValue<AirFrame>( address, 0 );

    if ( frame.mHasFog == 0 || frame.mShafts == kNoAirTexture ) {
        return float3( 0.0 );
    }

    uint width;
    uint height;
    airImages[frame.mShafts].GetDimensions( width, height );
    int2 first = int2( floor( uv * float2( width, height ) - 0.5 ) ) - kShaftFilterSide / 2 + 1;
    float3 sum = float3( 0.0 );
    float weights = 0.0;

    for ( int y = 0; y < kShaftFilterSide; ++y ) {
        for ( int x = 0; x < kShaftFilterSide; ++x ) {
            int2 tap = clamp( first + int2( x, y ), int2( 0 ), int2( width, height ) - 1 );
            float4 shaft = airImages[frame.mShafts].Load( int3( tap, 0 ) );
            float difference = abs( shaft.a - distance ) / max( min( shaft.a, distance ), 1e-3 );
            float weight = exp( -difference / kShaftDistanceTolerance ) + 1e-4;
            sum += shaft.rgb * weight;
            weights += weight;
        }
    }

    return sum / weights;
}
