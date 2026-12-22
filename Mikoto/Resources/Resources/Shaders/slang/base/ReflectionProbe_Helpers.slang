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

#include "Camera_Helpers.slang"
#include "ClusteringLights_Helpers.slang"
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

// Mirrors ReflectionProbeFrame in ReflectionProbeModule.hh: records in priority order, at most 64.
struct ReflectionProbeFrame {
    float4 mGridSize;    // the view's cluster grid
    uint64_t mRecords;
    uint64_t mClusters;  // uint2 per cluster: a bit per record that touches it ( ReflectionProbeCulling_Comp )
    uint mCount;
    uint mClusterCount;  // 0 without a grid
    uint mPadding[2];
};

// The probes to look at for one shading point: a bit per record, lowest first.
struct ReflectionProbeSet {
    uint64_t mRecords;
    uint2 mMask;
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

ReflectionProbeRecord LoadReflectionProbe( uint64_t records, uint index ) {
    return LoadBufferValue<ReflectionProbeRecord>( records, index * sizeof( ReflectionProbeRecord ) );
}

// Every probe of the view, for points away from the pixel being shaded.
ReflectionProbeSet GetAllReflectionProbes( uint64_t frameAddress ) {
    ReflectionProbeSet probes = {};

    if ( frameAddress != 0 ) {
        ReflectionProbeFrame frame = LoadBufferValue<ReflectionProbeFrame>( frameAddress, 0 );
        probes.mRecords = frame.mRecords;
        probes.mMask.x = frame.mCount >= 32 ? ~0u : ( 1u << frame.mCount ) - 1u;
        probes.mMask.y = frame.mCount >= 64 ? ~0u : frame.mCount > 32 ? ( 1u << ( frame.mCount - 32 ) ) - 1u : 0u;
    }

    return probes;
}

// The probes that touch the pixel's cluster; @p viewPosition is its surface in view space.
ReflectionProbeSet GetPixelReflectionProbes( CameraInfo camera, float3 viewPosition, float4 fragCoord ) {
    if ( camera.mReflectionProbes == 0 ) {
        return {};
    }

    ReflectionProbeFrame frame = LoadBufferValue<ReflectionProbeFrame>( camera.mReflectionProbes, 0 );

    if ( frame.mClusterCount == 0 ) {
        return GetAllReflectionProbes( camera.mReflectionProbes );
    }

    uint cluster = ComputeTileIndex( viewPosition, frame.mGridSize.xyz, camera.mPlanes.xy, fragCoord, camera.mScreenDimensions.xy );
    ReflectionProbeSet probes = { frame.mRecords, uint2( 0 ) };

    if ( frame.mCount > 0 && cluster < frame.mClusterCount ) {
        probes.mMask = LoadBufferValue<uint2>( frame.mClusters, cluster * sizeof( uint2 ) );
    }

    return probes;
}

// Takes the set's first record out; false once it is empty.
bool TakeReflectionProbe( inout ReflectionProbeSet probes, out uint index ) {
    index = probes.mMask.x != 0 ? firstbitlow( probes.mMask.x ) : 32 + firstbitlow( probes.mMask.y );

    if ( !any( probes.mMask != 0 ) ) {
        return false;
    }

    // x & ( x - 1 ) clears the lowest set bit.
    if ( probes.mMask.x != 0 ) {
        probes.mMask.x &= probes.mMask.x - 1u;
    }
    else {
        probes.mMask.y &= probes.mMask.y - 1u;
    }

    return true;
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

// Where a reflected ray is looked up in the probe's cube, and at what roughness.
struct ReflectionProbeLookup {
    float3 mDirection;
    float mRoughness;
};

// The lookup for reflected ray @p reflection from @p position: toward where the ray leaves the proxy,
// seen from the capture point. Outside the proxy, or without box projection, the ray itself.
//
// The cube's blur is that of a cone of the lobe's width seen from the capture point, at distance dc
// from the hit. The shading point sees the hit from distance ds, so the same cone covers ds / dc of
// that width there: near walls reflect sharper than far ones. Following Lagarde and de Rousiers
// ( "Moving Frostbite to Physically Based Rendering", 2014 ), the roughness is scaled by ds / dc, never
// raised, and rough surfaces keep their own, whose wide lobes the ratio says little about:
//
//   r' = lerp( min( r ds / dc, r ), r, r )
ReflectionProbeLookup GetReflectionProbeLookup( ReflectionProbeRecord probe, float3 position, float3 reflection, float roughness ) {
    ReflectionProbeLookup lookup = { reflection, roughness };

    if ( ( probe.mFlags & kReflectionProbeBoxProjectionBit ) == 0 ) {
        return lookup;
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
        return lookup;
    }

    float3 capture = ToProbeFrame( probe.mProxyRows, probe.mCapture.xyz );
    float3 toHit = origin + direction * distance - capture;
    float nearness = min( distance / max( length( toHit ), kReflectionProbeMinDirection ), 1.0 );
    lookup.mDirection = FromProbeAxes( probe.mProxyRows, toHit );
    lookup.mRoughness = lerp( roughness * nearness, roughness, roughness );
    return lookup;
}

// The shader's own cube array and sampler.
interface IReflectionProbeCubes {
    float3 SampleCube( uint cube, float3 direction, float lod );
}

// The probes' share of the specular environment at @p position for reflected ray @p reflection;
// @p remaining is the share left for the sky. @p roughness picks the mip, as for the sky cube.
float3 EvaluateReflectionProbes<Cubes : IReflectionProbeCubes>( Cubes cubes, ReflectionProbeSet probes, float3 position, float3 reflection,
    float roughness, out float remaining ) {
    remaining = 1.0;
    float3 radiance = float3( 0.0 );
    uint index;

    while ( remaining > kReflectionProbeMinWeight && TakeReflectionProbe( probes, index ) ) {
        ReflectionProbeRecord probe = LoadReflectionProbe( probes.mRecords, index );
        float weight = GetReflectionProbeWeight( probe, position );

        if ( weight <= kReflectionProbeMinWeight ) {
            continue;
        }

        ReflectionProbeLookup lookup = GetReflectionProbeLookup( probe, position, reflection, roughness );
        float lod = lookup.mRoughness * float( max( probe.mMipCount, 1u ) - 1u );
        radiance += cubes.SampleCube( probe.mCube, lookup.mDirection, lod ) * probe.mCapture.w * weight * remaining;
        remaining *= 1.0 - weight;
    }

    return radiance;
}

#endif
