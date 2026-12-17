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

// Reflection probes in shading ( renderer/ReflectionProbeModule, scene/ReflectionProbeComponent ).
//
// A probe's influence volume ( box or sphere, with a blend band inside its edge ) says how much of
// a pixel's specular environment it supplies. Probes are visited in priority order and each takes
// its weight of what is left, after Unity HDRP's reflection hierarchy; the sky cube gets the rest:
//
//   L = sum_i w_i L_i prod_{j<i} ( 1 - w_j ) + L_sky prod_i ( 1 - w_i )
//
// Parallax correction ( Lagarde and Zanuttini, "Local Image-based Lighting With Parallax-corrected
// Cubemaps", SIGGRAPH 2012 ): the reflected ray leaves the shading point and hits the probe's proxy
// shape, which stands for the room's walls; the cube is looked up from its capture point toward that
// hit instead of along the ray, so reflections stay put on nearby walls as the camera moves.

#ifndef MIKOTO_REFLECTION_PROBE_HELPERS
#define MIKOTO_REFLECTION_PROBE_HELPERS

#include "Memory_Helpers.slang"

static const uint kReflectionProbeFaceCount = 6;

// ReflectionProbeRecord::mFlags ( kReflectionProbe* in ReflectionProbeModule.hh ).
static const uint kReflectionProbeSphereBit = 1u << 0;
static const uint kReflectionProbeBoxProjectionBit = 1u << 1;

// Weights and what is left below this contribute nothing visible.
static const float kReflectionProbeMinWeight = 1e-3;
// Ray components closer to zero than this are treated as this, so the slab test never divides by zero.
static const float kReflectionProbeMinDirection = 1e-6;

// Mirrors ReflectionProbeRecord in ReflectionProbeModule.hh: the float4s lead, so the C++ and
// shader layouts agree.
struct ReflectionProbeRecord {
    float4 mInfluenceRows[3];// world to the influence frame: rotation rows, w the translation
    float4 mInfluenceExtents;// half extents in metres; w the sphere radius
    float4 mProxyRows[3];    // world to the proxy frame
    float4 mProxyExtents;
    float4 mCapture;         // the capture position; w the intensity
    uint mCube;              // the prefiltered cube's bindless index
    uint mMipCount;
    uint mFlags;
    float mBlendDistance;    // the influence fades over this distance inside its edge, in metres
};

// Mirrors ReflectionProbeFrame in ReflectionProbeModule.hh: records in priority order.
struct ReflectionProbeFrame {
    uint64_t mRecords;
    uint mCount;
    uint mPadding;
};

// The direction of a cube texel, inverse of cube sampling's face mapping: +X, -X, +Y, -Y, +Z, -Z,
// with uv from the face's top left.
float3 CubeFaceDirection( uint face, float2 uv ) {
    float2 p = uv * 2.0 - 1.0;

    switch ( face ) {
        case 0:
            return float3( 1.0, -p.y, -p.x );
        case 1:
            return float3( -1.0, -p.y, p.x );
        case 2:
            return float3( p.x, 1.0, p.y );
        case 3:
            return float3( p.x, -1.0, -p.y );
        case 4:
            return float3( p.x, -p.y, 1.0 );
        default:
            return float3( -p.x, -p.y, -1.0 );
    }
}

float3 ToProbeFrame( float4 rows[3], float3 position ) {
    return float3( dot( rows[0].xyz, position ) + rows[0].w, dot( rows[1].xyz, position ) + rows[1].w, dot( rows[2].xyz, position ) + rows[2].w );
}

float3 ToProbeAxes( float4 rows[3], float3 direction ) {
    return float3( dot( rows[0].xyz, direction ), dot( rows[1].xyz, direction ), dot( rows[2].xyz, direction ) );
}

// The rows are orthonormal: the inverse rotation is their transpose.
float3 FromProbeAxes( float4 rows[3], float3 direction ) {
    return direction.x * rows[0].xyz + direction.y * rows[1].xyz + direction.z * rows[2].xyz;
}

// How much of @p position the probe covers: 1 deep inside, falling to 0 across the blend band.
float GetReflectionProbeWeight( ReflectionProbeRecord probe, float3 position ) {
    float3 p = ToProbeFrame( probe.mInfluenceRows, position );
    float3 inside = probe.mInfluenceExtents.xyz - abs( p );
    float depth = ( probe.mFlags & kReflectionProbeSphereBit ) != 0 ? probe.mInfluenceExtents.w - length( p ) : min( inside.x, min( inside.y, inside.z ) );

    if ( depth <= 0.0 ) {
        return 0.0;
    }

    return probe.mBlendDistance > 0.0 ? saturate( depth / probe.mBlendDistance ) : 1.0;
}

// The look-up direction for reflected ray @p reflection from @p position: toward where the ray leaves
// the proxy, seen from the capture point. Outside the proxy, or without box projection, the ray itself.
float3 GetReflectionProbeDirection( ReflectionProbeRecord probe, float3 position, float3 reflection ) {
    if ( ( probe.mFlags & kReflectionProbeBoxProjectionBit ) == 0 ) {
        return reflection;
    }

    float3 origin = ToProbeFrame( probe.mProxyRows, position );
    float3 direction = ToProbeAxes( probe.mProxyRows, reflection );
    float distance;

    if ( ( probe.mFlags & kReflectionProbeSphereBit ) != 0 ) {
        // |o + t d| = r with |d| = 1: t = -b + sqrt( b^2 - c ), b = o.d, c = o.o - r^2 ( the far root ).
        float b = dot( origin, direction );
        float c = dot( origin, origin ) - probe.mProxyExtents.w * probe.mProxyExtents.w;
        distance = -b + sqrt( max( b * b - c, 0.0 ) );
    }
    else {
        // Slab test from inside: the nearest of each axis' far plane.
        float3 safe = select( abs( direction ) < kReflectionProbeMinDirection, kReflectionProbeMinDirection, direction );
        float3 far = max( ( probe.mProxyExtents.xyz - origin ) / safe, ( -probe.mProxyExtents.xyz - origin ) / safe );
        distance = min( far.x, min( far.y, far.z ) );
    }

    if ( distance <= 0.0 ) {
        return reflection;
    }

    float3 capture = ToProbeFrame( probe.mProxyRows, probe.mCapture.xyz );
    return FromProbeAxes( probe.mProxyRows, origin + direction * distance - capture );
}

// The shader's own cube array and sampler.
interface IReflectionProbeCubes {
    float3 SampleCube( uint cube, float3 direction, float lod );
}

// The probes' share of the specular environment at @p position for reflected ray @p reflection;
// @p remaining is the share left for the sky. @p roughness picks the mip, as for the sky cube.
float3 EvaluateReflectionProbes<Cubes : IReflectionProbeCubes>( Cubes cubes, uint64_t frameAddress, float3 position, float3 reflection,
    float roughness, out float remaining ) {
    remaining = 1.0;
    float3 radiance = float3( 0.0 );

    if ( frameAddress == 0 ) {
        return radiance;
    }

    ReflectionProbeFrame frame = LoadBufferValue<ReflectionProbeFrame>( frameAddress, 0 );

    for ( uint index = 0; index < frame.mCount && remaining > kReflectionProbeMinWeight; ++index ) {
        ReflectionProbeRecord probe = LoadBufferValue<ReflectionProbeRecord>( frame.mRecords, index * sizeof( ReflectionProbeRecord ) );
        float weight = GetReflectionProbeWeight( probe, position );

        if ( weight <= kReflectionProbeMinWeight ) {
            continue;
        }

        float lod = roughness * float( max( probe.mMipCount, 1u ) - 1u );
        float3 direction = GetReflectionProbeDirection( probe, position, reflection );
        radiance += cubes.SampleCube( probe.mCube, direction, lod ) * probe.mCapture.w * weight * remaining;
        remaining *= 1.0 - weight;
    }

    return radiance;
}

#endif
