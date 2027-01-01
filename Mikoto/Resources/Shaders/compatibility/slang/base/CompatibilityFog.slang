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

// Fog between the camera and a point, in closed form: no light shafts, no glow around lamps, and no noise. The sun and the sky
// light it as if nothing stood in their way.

#pragma once

#include "CompatibilityIBL.slang"
#include "CompatibilityLighting.slang"

static const float kFogBox = 1.0;
static const float kFogSphere = 2.0;
static const float kFogLowestExponent = -80.0;
static const float kFogHighestExponent = 40.0;
static const float kFogSeriesLimit = 0.001;

// The sky's mean light around a point, divided by pi: half from above, half from below.
float3 GetFogAmbient() {
    if ( frame.Environment.x <= 0.0 || frame.Environment.w == 0.0 ) {
        return float3( 0.0 );
    }

    uint width, height;
    environmentAtlas.GetDimensions( width, height );
    uint2 tileSize = uint2( width, height / ( kEnvironmentSpecularLevels + 1u ) ) - 2u * kEnvironmentGutter;
    float3 above = ReadFilteredEnvironment( EnvironmentUV( float3( 0.0, 1.0, 0.0 ) ), kEnvironmentDiffuseLayer, tileSize );
    float3 below = ReadFilteredEnvironment( EnvironmentUV( float3( 0.0, -1.0, 0.0 ) ), kEnvironmentDiffuseLayer, tileSize );
    return ( above + below ) * 0.5 * frame.Environment.x;
}

// Henyey and Greenstein's phase function.
float GetFogPhase( float cosine, float g ) {
    float base = max( 1.0 + g * g - 2.0 * g * cosine, kEpsilon );
    return ( 1.0 - g * g ) / ( 4.0 * kPi * base * sqrt( base ) );
}

// Where a ray runs through the fog, in metres along it.
float2 GetFogInterval( Fog fog, float3 origin, float3 direction, float distance ) {
    float2 range = float2( 0.0, min( distance, fog.Height.z ) );

    if ( fog.Extinction.w != kFogBox && fog.Extinction.w != kFogSphere ) {
        return range;
    }

    float3 start = mul( fog.WorldToLocal, float4( origin, 1.0 ) ).xyz;
    float3 step = mul( fog.WorldToLocal, float4( direction, 0.0 ) ).xyz;
    range.y = distance;

    if ( fog.Extinction.w == kFogBox ) {
        float3 safe = select( abs( step ) < 1e-9, float3( 1e-9 ), step );
        float3 first = ( -0.5 - start ) / safe;
        float3 second = ( 0.5 - start ) / safe;
        float3 near = min( first, second );
        float3 far = max( first, second );
        return float2( max( range.x, max( near.x, max( near.y, near.z ) ) ), min( range.y, min( far.x, min( far.y, far.z ) ) ) );
    }

    // |start + t step| = 1/2
    float a = dot( step, step );
    float b = dot( start, step );
    float c = dot( start, start ) - 0.25;
    float root = b * b - a * c;

    if ( root <= 0.0 || a <= 0.0 ) {
        return float2( 0.0 );
    }

    root = sqrt( root );
    return float2( max( range.x, ( -b - root ) / a ), min( range.y, ( -b + root ) / a ) );
}

// How many metres at full density a stretch of the ray counts as. With falloff k above the height h,
//
//   integral_0^L exp( -k ( y + t d - h ) ) dt = exp( e ) L expm1( x ) / x,   e = -k ( y - h ), x = -k d L
float GetFogDepth( Fog fog, float3 origin, float3 direction, float2 interval ) {
    float length = max( interval.y - interval.x, 0.0 );

    if ( fog.Height.x <= 0.0 ) {
        return length;
    }

    float exponent = clamp( -fog.Height.x * ( origin.y + direction.y * interval.x - fog.Height.y ), kFogLowestExponent, kFogHighestExponent );
    float variation = clamp( -fog.Height.x * direction.y * length, kFogLowestExponent, kFogHighestExponent );
    float mean = abs( variation ) < kFogSeriesLimit ? 1.0 + variation * 0.5 : ( exp( variation ) - 1.0 ) / variation;
    return exp( exponent ) * length * mean;
}

// Light from a point, or from the sky at a distance, as it arrives at the camera.
float3 ApplyFog( float3 radiance, float3 origin, float3 direction, float distance ) {
    if ( frame.Lighting.z == 0u ) {
        return radiance;
    }

    float3 ambient = GetFogAmbient();

    for ( uint index = 0; index < frame.Lighting.z; ++index ) {
        Fog fog = frame.Fogs[index];
        float3 depth = fog.Extinction.rgb * GetFogDepth( fog, origin, direction, GetFogInterval( fog, origin, direction, distance ) );
        float3 light = ambient;

        for ( uint i = 0; i < frame.Lighting.x; ++i ) {
            Light source = frame.Lights[i];

            if ( source.PositionType.w <= 0.0 ) {
                light += source.Radiance.rgb * GetFogPhase( dot( direction, -source.DirectionRadius.xyz ), fog.Scattering.w );
            }
        }

        float3 transmittance = exp( -depth );
        float3 albedo = fog.Scattering.rgb / max( fog.Extinction.rgb, 1e-9 );
        radiance = radiance * transmittance + light * albedo * ( 1.0 - transmittance );
    }

    return radiance;
}

float3 ApplyFog( float3 radiance, float3 position ) {
    float3 offset = position - frame.CameraPosition.xyz;
    float distance = length( offset );
    return ApplyFog( radiance, frame.CameraPosition.xyz, offset / max( distance, kEpsilon ), distance );
}
