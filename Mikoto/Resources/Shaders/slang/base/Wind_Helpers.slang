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

// The world wind field, mirrored from Scene/Sources/Wind.cc (CPU parity: cloth, particles and
// the debug overlay sample the same formulas). After Rockenbeck, "Blowing from the West:
// Simulating Wind in Ghost of Tsushima", GDC 2021: a prevailing flow, gusts as noise that
// travels with the wind, local areas, and short-lived emitters.
//
// Buffer layout ( WeatherModule ): WindFieldHeader, kMaxWindAreas WindAreaData records,
// then kMaxWindEmitters WindEmitterData records.

#pragma once

#include "Memory_Helpers.slang"

static const uint kMaxWindAreas = 64;
static const uint kMaxWindEmitters = 32;

static const uint kWindAreaDirectional = 0;
static const uint kWindAreaSphere = 2;

static const uint kWindEmitterRadial = 0;
static const uint kWindEmitterVortex = 1;
static const uint kWindEmitterDirectional = 2;

static const float kMinWindSpeed = 0.001;
static const float kMinWindFalloff = 0.001;
static const float kMinGustSize = 0.1;
static const float kDetailOctaveScale = 2.03;
static const float kDetailOctaveWeight = 0.35;
static const float kSideLift = 0.15;
static const uint kTurbulenceSeed = 0x9E3779B9u;
static const float kUnitFromHash = 1.0 / 16777216.0;

struct WindFieldHeader {
    float mTime;
    uint mAreaCount;
    uint mEmitterCount;
    uint mReserved;
};

struct WindAreaData {
    float4x4 mWorldToLocal;  // Area volume to the unit cube or sphere.
    float4 mVelocityFalloff; // xyz velocity ( m/s ), w edge falloff.
    float4 mGusts;           // Strength, evolution rate ( Hz ), size ( m ), turbulence ( m/s ).
    uint4 mControl;          // Shape, seed.
};

struct WindEmitterData {
    float4 mPositionRadius;    // Centre, radius ( m ).
    float4 mDirectionStrength; // Unit direction or axis, peak speed ( m/s ).
    float4 mTiming;            // Age, duration ( s ).
    uint4 mControl;            // Kind.
};

static const uint kWindAreasOffset = 16;
static const uint kWindEmittersOffset = kWindAreasOffset + kMaxWindAreas * 112;

// PCG-style 3D integer hash ( Jarzynski and Olano, JCGT 2020 ); top 24 bits to [0, 1).
float WindHash01( uint3 v ) {
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;

    return float( v.x >> 8u ) * kUnitFromHash;
}

// Value noise on the lattice ( x, z, t ) with the quintic fade u = 6f^5 - 15f^4 + 10f^3.
float WindValueNoise( float3 p, uint seed ) {
    float3 cell = floor( p );
    float3 f = p - cell;
    float3 u = f * f * f * ( f * ( f * 6.0 - 15.0 ) + 10.0 );
    uint3 base = uint3( int3( cell ) ) + uint3( seed, 0, 0 );

    float x00 = lerp( WindHash01( base + uint3( 0, 0, 0 ) ), WindHash01( base + uint3( 1, 0, 0 ) ), u.x );
    float x10 = lerp( WindHash01( base + uint3( 0, 1, 0 ) ), WindHash01( base + uint3( 1, 1, 0 ) ), u.x );
    float x01 = lerp( WindHash01( base + uint3( 0, 0, 1 ) ), WindHash01( base + uint3( 1, 0, 1 ) ), u.x );
    float x11 = lerp( WindHash01( base + uint3( 0, 1, 1 ) ), WindHash01( base + uint3( 1, 1, 1 ) ), u.x );

    return lerp( lerp( x00, x10, u.y ), lerp( x01, x11, u.y ), u.z );
}

// Two octaves, recentred:  N( q ) = 2 ( n( q ) + w n( 2.03 q ) ) / ( 1 + w ) - 1  in [-1, 1].
float WindGustNoise( float3 q, uint seed ) {
    float broad = WindValueNoise( q, seed );
    float detail = WindValueNoise( q * kDetailOctaveScale, seed + 1u );

    return ( broad + detail * kDetailOctaveWeight ) / ( 1.0 + kDetailOctaveWeight ) * 2.0 - 1.0;
}

// One area. With v its velocity, d = v / |v|, s = normalize( -d.z, 0.15, d.x ) across the wind,
// L the gust size and f the evolution rate, gusts scroll downwind with the flow:
//
//   q    = ( ( p.xz - v.xz t ) / L, f t )
//   g    = max( 0, 1 + a_gust N( q ) ),   l = N( q, seed ^ kTurbulenceSeed )
//   wind = w ( v g + s l a_turbulence )
//
// Bounded areas fade in by w = smoothstep( 0, falloff, 1 - 2 |local| ) and give nothing outside.
float3 SampleWindArea( WindAreaData area, float3 position, float time ) {
    float weight = 1.0;

    if ( area.mControl.x != kWindAreaDirectional ) {
        float3 local = mul( area.mWorldToLocal, float4( position, 1.0 ) ).xyz;
        float distance = 2.0 * ( area.mControl.x == kWindAreaSphere ? length( local ) : max( abs( local.x ), max( abs( local.y ), abs( local.z ) ) ) );

        if ( distance >= 1.0 ) {
            return 0;
        }

        weight = smoothstep( 0.0, max( area.mVelocityFalloff.w, kMinWindFalloff ), 1.0 - distance );
    }

    float3 velocity = area.mVelocityFalloff.xyz;
    float speed = length( velocity );
    float3 direction = speed > kMinWindSpeed ? velocity / speed : float3( 1, 0, 0 );
    float3 side = normalize( float3( -direction.z, kSideLift, direction.x ) );

    float2 scrolled = ( position.xz - velocity.xz * time ) / max( area.mGusts.z, kMinGustSize );
    float3 q = float3( scrolled, time * area.mGusts.y );

    float gust = max( 0.0, 1.0 + area.mGusts.x * WindGustNoise( q, area.mControl.y ) );
    float lateral = WindGustNoise( q, area.mControl.y ^ kTurbulenceSeed );

    return ( velocity * gust + side * lateral * area.mGusts.w ) * weight;
}

// One emitter, with r the distance to its centre c, R its radius, S its peak speed and a its
// axis. Reach k = ( 1 - r / R )^2 and envelope e = ( 1 - age / duration )^2 fade it in space
// and time:
//
//   radial:      ( p - c ) / r  S k e
//   vortex:      normalize( a x ( p - c ) )  S k e
//   directional: a S k e
float3 SampleWindEmitter( WindEmitterData emitter, float3 position ) {
    float3 offset = position - emitter.mPositionRadius.xyz;
    float distance = length( offset );
    float radius = emitter.mPositionRadius.w;

    if ( distance >= radius || emitter.mTiming.y <= 0.0 ) {
        return 0;
    }

    float reach = 1.0 - distance / radius;
    float life = saturate( 1.0 - emitter.mTiming.x / emitter.mTiming.y );
    float speed = emitter.mDirectionStrength.w * reach * reach * life * life;
    float3 axis = emitter.mDirectionStrength.xyz;

    if ( emitter.mControl.x == kWindEmitterRadial ) {
        return distance > kMinWindSpeed ? offset / distance * speed : 0;
    }

    if ( emitter.mControl.x == kWindEmitterVortex ) {
        float3 swirl = cross( axis, offset );
        float swirlLength = length( swirl );

        return swirlLength > kMinWindSpeed ? swirl / swirlLength * speed : 0;
    }

    return axis * speed;
}

// Total wind ( m/s ) at a world position: every area plus every emitter. A null field is calm.
float3 SampleWindField( uint64_t field, float3 position ) {
    if ( field == 0 ) {
        return 0;
    }

    WindFieldHeader header = LoadBufferValue<WindFieldHeader>( field, 0 );
    uint areaCount = min( header.mAreaCount, kMaxWindAreas );
    uint emitterCount = min( header.mEmitterCount, kMaxWindEmitters );
    float3 result = 0;

    for ( uint index = 0; index < areaCount; ++index ) {
        result += SampleWindArea( LoadBufferValue<WindAreaData>( field, kWindAreasOffset + index * sizeof( WindAreaData ) ), position, header.mTime );
    }

    for ( uint index = 0; index < emitterCount; ++index ) {
        result += SampleWindEmitter( LoadBufferValue<WindEmitterData>( field, kWindEmittersOffset + index * sizeof( WindEmitterData ) ), position );
    }

    return result;
}

// Wind field time, for shaders that animate sway phase.
float WindFieldTime( uint64_t field ) {
    return field != 0 ? LoadBufferValue<float>( field, 0 ) : 0.0;
}
