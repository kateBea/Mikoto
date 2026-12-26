//    Copyright 2026 ã‚±ã‚¤ãƒˆ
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

// Cluster-list layouts, screen/depth indexing and light-bound intersection tests. The producer
// and forward shading consumers share the same cluster address calculation.

#pragma once

#include "LightInfo.slang"

// ============================================================================
// CONSTANTS
// ============================================================================

static const uint MAX_LIGHT_CLUSTERS = 256;
// Matches kMaxActiveLights and ClusterParameters in the CPU prepass records.
static const uint kMaxClusteredLights = 16384;
static const uint kClusterLightMaskBits = 32;
static const uint kClusterLightMaskWords = ( kMaxClusteredLights + kClusterLightMaskBits - 1 ) / kClusterLightMaskBits;
static const uint kClusterLightStorageWords = kClusterLightMaskWords > MAX_LIGHT_CLUSTERS ? kClusterLightMaskWords : MAX_LIGHT_CLUSTERS;

static const float LIGHT_MIN_INFLUENCE = 0.001f;

// ============================================================================
// STRUCTS
// ============================================================================

struct ClusterHeader {
    float4 mCenter;
    float4 mClosestPoint;
    float4 mDistanceSquared;

    float4 mMinPoint;
    float4 mMaxPoint;

    // Active lights affecting this cluster
    uint mCount;
    uint mPadding[3];
};

struct Cluster {
    float4 mCenter;
    float4 mClosestPoint;
    float4 mDistanceSquared;

    float4 mMinPoint;
    float4 mMaxPoint;

    // Active lights affecting this cluster
    uint mCount;
    uint mPadding[3];

    // Indices into the global lights list
    // Sparse clusters use the first MAX_LIGHT_CLUSTERS words as an index list.
    // When mPadding[0] is set, the same storage holds membership bits instead.
    uint mLightIndices[kClusterLightStorageWords];
};

// The fixed-size header and individual indices can be loaded independently.
ClusterHeader LoadClusterHeader( uint64_t address, uint clusterIndex ) {
    return LoadBufferValue<ClusterHeader>( address, clusterIndex * sizeof( Cluster ) );
}

uint LoadClusterLight( uint64_t address, uint clusterIndex, uint lightIndex ) {
    return LoadBufferValue<uint>( address, clusterIndex * sizeof( Cluster ) + sizeof( ClusterHeader ) + lightIndex * sizeof( uint ) );
}

// Dense clusters keep exact membership rather than falling back to all scene
// lights per pixel. Iteration skips empty mask words and enumerates set bits.
struct ClusterLightIterator {
    uint64_t mAddress;
    uint mClusterIndex;
    uint mActiveLightCount;
    uint mEntryCount;
    uint mNextEntry;
    uint mMask;
    bool mUsesMask;
    bool mUsesGlobalList;
};

// Three modes: the global list ( no cluster ), a sparse index list of up to MAX_LIGHT_CLUSTERS
// entries, or a dense bit mask of one bit per active light ( mPadding[0] set ).
ClusterLightIterator GetClusterLightIterator( uint64_t address, uint clusterIndex,
    ClusterHeader cluster, uint activeLightCount, bool hasCluster = true ) {
    ClusterLightIterator iterator = ( ClusterLightIterator )0;
    iterator.mAddress = address;
    iterator.mClusterIndex = clusterIndex;
    iterator.mActiveLightCount = activeLightCount;
    iterator.mUsesGlobalList = !hasCluster;
    iterator.mUsesMask = hasCluster && cluster.mPadding[0] != 0;
    iterator.mEntryCount = !hasCluster ? activeLightCount : iterator.mUsesMask ?
        ( activeLightCount + kClusterLightMaskBits - 1 ) / kClusterLightMaskBits : min( cluster.mCount, MAX_LIGHT_CLUSTERS );

    return iterator;
}

// Next light of the cluster. Mask mode skips empty words, then takes the lowest set bit and
// clears it ( mask &= mask - 1 ): light = word * 32 + firstbitlow( mask ).
bool GetNextClusterLight( inout ClusterLightIterator iterator, out uint lightIndex ) {
    lightIndex = 0;

    if ( !iterator.mUsesMask ) {
        if ( iterator.mNextEntry >= iterator.mEntryCount ) {
            return false;
        }

        lightIndex = iterator.mUsesGlobalList ? iterator.mNextEntry :
            LoadClusterLight( iterator.mAddress, iterator.mClusterIndex, iterator.mNextEntry );
        ++iterator.mNextEntry;

        return lightIndex < iterator.mActiveLightCount;
    }

    while ( iterator.mMask == 0 ) {
        if ( iterator.mNextEntry >= iterator.mEntryCount ) {
            return false;
        }
        iterator.mMask = LoadClusterLight( iterator.mAddress, iterator.mClusterIndex, iterator.mNextEntry );
        ++iterator.mNextEntry;
    }

    lightIndex = ( iterator.mNextEntry - 1 ) * kClusterLightMaskBits + uint( firstbitlow( iterator.mMask ) );
    iterator.mMask &= iterator.mMask - 1;

    return lightIndex < iterator.mActiveLightCount;
}

// ============================================================================
// HELPERS
// ============================================================================

// Flattened cluster index of a fragment. X/Y are screen tiles from the top-left pixel; Z inverts
// LightCullingAABBGen's logarithmic slices, which allocate more detail near the camera:
//
//   slice = floor( ln( -z / near ) * S / ln( far / near ) ),   index = x + y X + slice X Y
//
// Forward shading and debug presentation share this exact lookup, for perspective and
// orthographic cameras alike.
uint ComputeTileIndex( float3 viewPos, float3 gridSize, float2 planes, float4 fragCoord, float2 screenDimensions ) {
    float nearZ = max( planes.x, 1e-4 );
    float farZ = max( planes.y, nearZ + 1e-4 );
    uint zTile = uint( clamp( floor( log( max( -viewPos.z, nearZ ) / nearZ ) * gridSize.z / log( farZ / nearZ ) ), 0.0,
                              gridSize.z - 1 ) );

    float2 tileSize = screenDimensions / gridSize.xy;
    uint xTile = uint( clamp( floor( fragCoord.x / tileSize.x ), 0.0, gridSize.x - 1 ) );
    uint yTile = uint( clamp( floor( fragCoord.y / tileSize.y ), 0.0, gridSize.y - 1 ) );

    return xTile + yTile * uint( gridSize.x ) + zTile * uint( gridSize.x * gridSize.y );
}

// Distance at which inverse-square intensity I / d^2 falls to the influence threshold: sqrt( I / threshold ).
float GetPointLightRadius( float intensity ) {
    return sqrt( intensity / LIGHT_MIN_INFLUENCE );
}

float GetLightAttenuation( float dist ) {
    return 1.0 / ( dist * dist );
}

// Blue -> green -> red ramp over 0 .. MAX_LIGHT_CLUSTERS lights.
float3 GetHeatMapColor( uint count ) {
    float intensity = clamp( float( count ) / float( MAX_LIGHT_CLUSTERS ), 0.0, 1.0 );

    float3 color = float3( 0.0 );
    color.r = intensity;
    color.g = 1.0 - abs( intensity - 0.5 ) * 2.0;
    color.b = 1.0 - intensity;

    return color;
}

// Point where the line from start to end crosses the view plane -z = zDistance.
float3 LineIntersectionWithZPlane( float3 startPoint, float3 endPoint, float zDistance ) {
    float3 direction = endPoint - startPoint;
    float3 normal = float3( 0.0, 0.0, -1.0 );

    float t = ( zDistance - dot( normal, startPoint ) ) / dot( normal, direction );

    return startPoint + t * direction;
}

// View-space point on the near plane under a screen pixel.
float3 ScreenToView( float2 screenCoord, float2 screenDimensions, float4x4 viewInverseProj ) {
    float2 res = screenDimensions;

    float2 xy = screenCoord / res * 2.0 - 1.0;
    xy.y = -xy.y;// Vulkan uses a negative-height viewport; screen y grows downward.
    float4 ndc = float4( xy, 0.0, 1.0 );
    float4 v = mul( viewInverseProj, ndc );
    v /= v.w;

    return v.xyz;
}

// Find the squared distance from a sphere center to the closest point of the cluster AABB. The
// sphere intersects when that distance is within its squared radius.
bool SphereAABBIntersection( float3 center, float radius, float3 aabbMin, float3 aabbMax ) {
    float3 closest = clamp( center, aabbMin, aabbMax );

    float3 diff = closest - center;
    float distSq = dot( diff, diff );

    return distSq <= ( radius * radius );
}

bool TestSphereAABBPointLight( BufferReference<LightInfo> lightPtr, uint32_t index, ClusterHeader cluster,
                               float4x4 view ) {
    float3 center = mul( view, float4( lightPtr[index].mPosition.xyz, 1.0 ) ).xyz;

    float radius = max( lightPtr[index].mRadius, 0.0 );

    float3 aabbMin = cluster.mMinPoint.xyz;
    float3 aabbMax = cluster.mMaxPoint.xyz;

    return SphereAABBIntersection( center, radius, aabbMin, aabbMax );
}

// Spot light against a cluster, in three tests that never drop a contributing light:
//
//   1. The range sphere around the apex.
//   2. Wronski's tight sphere around the spherical sector: for cos >= 1/sqrt( 2 ) centred
//      R / ( 2 cos ) along the axis with that radius, otherwise centred R cos with radius R sin.
//   3. The cluster's bounding sphere ( centre c, radius r ) against the infinite cone: with
//      axial a = ( c - apex ).axis and radial distance d, reject when a < -r or
//      d cos - a sin > r.
//
// Cone/sphere rejection follows Wronski, also compared by Coenen:
// https://bartwronski.com/2017/04/13/cull-that-cone/
// https://simoncoenen.com/blog/programming/graphics/SpotlightCulling#method-3-bounding-spheres-around-aabbs-conesphere
// Keep the sphere radius as length(halfExtent), not squared length. The light
// range is radial distance (a spherical sector), rather than flat-cone height.
bool TestSpotAABB( LightInfo light, ClusterHeader cluster, float4x4 view ) {
    float3 apex = mul( view, float4( light.mPosition.xyz, 1 ) ).xyz;
    if ( light.mRadius <= 0 ||
         !SphereAABBIntersection( apex, light.mRadius, cluster.mMinPoint.xyz, cluster.mMaxPoint.xyz ) ) {
        return false;
    }

    float3 axis = normalize( mul( view, float4( light.mDirection.xyz, 0 ) ).xyz );
    float3 center = ( cluster.mMinPoint.xyz + cluster.mMaxPoint.xyz ) * 0.5;
    float radius = length( ( cluster.mMaxPoint.xyz - cluster.mMinPoint.xyz ) * 0.5 );
    float3 offset = center - apex;
    float axial = dot( offset, axis );
    float radial = sqrt( max( dot( offset, offset ) - axial * axial, 0 ) );
    float cosine = clamp( light.mOuterCutOff, 0.001, 1 );
    float sine = sqrt( max( 1 - cosine * cosine, 0 ) );

    // Wronski's tight sector sphere removes additional AABB corner false positives
    // before the cone test. Both branches enclose the entire radial-range sector,
    // including the apex and the outer rim; no contributing spotlight is dropped.
    const float kConeSphereSplitCosine = 0.7071067811865476;
    float sphereOffset = cosine >= kConeSphereSplitCosine ? light.mRadius / ( 2 * cosine ) : light.mRadius * cosine;
    float sphereRadius = cosine >= kConeSphereSplitCosine ? sphereOffset : light.mRadius * sine;
    if ( !SphereAABBIntersection( apex + axis * sphereOffset, sphereRadius, cluster.mMinPoint.xyz, cluster.mMaxPoint.xyz ) ) {
        return false;
    }

    // Bounding sphere against the infinite cone and its forward half-space.
    // The preceding finite-range sphere test limits the cone without false negatives.
    return axial >= -radius && radial * cosine - axial * sine <= radius;
}
