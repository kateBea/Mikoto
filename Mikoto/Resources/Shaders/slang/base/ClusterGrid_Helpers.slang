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

// The view cut into clusters: tiles across the screen, slices in depth. Lights, decals and
// reflection probes are looked up by the cluster a point lies in, so only what can reach it is tested.

#pragma once

#include "BufferReference.slang"

// The first depth slice ends here, in metres. Little but the player's own hands lies nearer; the
// other slices grow evenly in ratio from here to the far plane instead of from the near one.
static const float kFirstClusterSliceEnd = 3.0;

// A cluster's box in view space ( LightCullingAABBGen_Comp ).
struct ClusterBounds {
    float4 mCenter;
    float4 mHalfSize;
};

ClusterBounds LoadClusterBounds( uint64_t bounds, uint cluster ) {
    return LoadBufferValue<ClusterBounds>( bounds, cluster * sizeof( ClusterBounds ) );
}

// Where the first slice ends for a camera's planes ( x near, y far ).
float GetFirstClusterSliceEnd( float2 planes ) {
    return clamp( kFirstClusterSliceEnd, max( planes.x, 1e-4 ), max( planes.y, 2e-4 ) );
}

// View depth at which a slice begins, with e the end of the first slice and S slices:
//
//   d( 0 ) = near,   d( k ) = e ( far / e )^( ( k - 1 ) / ( S - 1 ) )
float GetClusterSliceDepth( uint slice, uint sliceCount, float2 planes ) {
    float first = GetFirstClusterSliceEnd( planes );
    return slice == 0 ? planes.x : first * pow( max( planes.y, first ) / first, float( slice - 1 ) / float( max( sliceCount, 2u ) - 1 ) );
}

// The slice of a view depth, the inverse of GetClusterSliceDepth.
uint GetClusterSlice( float depth, uint sliceCount, float2 planes ) {
    float first = GetFirstClusterSliceEnd( planes );
    if ( depth < first ) {
        return 0;
    }

    float slices = float( max( sliceCount, 2u ) - 1 );
    return min( 1 + uint( log( depth / first ) * slices / max( log( max( planes.y, first ) / first ), 1e-4 ) ), sliceCount - 1 );
}

uint GetClusterIndex( uint2 tile, uint slice, uint3 grid ) {
    return ( slice * grid.y + tile.y ) * grid.x + tile.x;
}

// The cluster of a pixel ( fragCoord, from the top left ) and its point in view space, for
// perspective and orthographic cameras alike.
uint GetPixelCluster( uint3 grid, float2 planes, float2 screenDimensions, float3 viewPosition, float2 fragCoord ) {
    uint2 tile = uint2( clamp( fragCoord / screenDimensions * float2( grid.xy ), 0.0, float2( grid.xy ) - 1.0 ) );
    return GetClusterIndex( tile, GetClusterSlice( -viewPosition.z, grid.z, planes ), grid );
}

// Half a box's extent along L: sum_i |dot( a_i, L )|, with a_i its half axes.
float GetBoxExtent( float3 axes[3], float3 axis ) {
    return abs( dot( axes[0], axis ) ) + abs( dot( axes[1], axis ) ) + abs( dot( axes[2], axis ) );
}

// An oriented box ( centre c, half axes a_i, view-aligned half extent e ) against the cluster's
// axis-aligned one ( centre m, half size h ). They are disjoint when some axis L separates them:
//
//   |dot( c - m, L )| > sum_i |dot( a_i, L )| + dot( h, |L| )
//
// Testing the three view axes and the box's three axes ( of the fifteen of the full separating axis
// theorem, the edge cross products are left out ) keeps a few boxes that only nearly touch: shading
// rejects their pixels exactly. Ericson, Real-Time Collision Detection, 4.4.1.
bool BoxTouchesCluster( float3 center, float3 axes[3], float3 extent, ClusterBounds cluster ) {
    float3 offset = center - cluster.mCenter.xyz;

    if ( any( abs( offset ) > extent + cluster.mHalfSize.xyz ) ) {
        return false;
    }

    for ( uint i = 0; i < 3; ++i ) {
        float3 axis = axes[i];
        if ( dot( axis, axis ) <= 0.0 ) {
            continue;
        }

        if ( abs( dot( offset, axis ) ) > GetBoxExtent( axes, axis ) + dot( cluster.mHalfSize.xyz, abs( axis ) ) ) {
            return false;
        }
    }

    return true;
}

// A sphere against the cluster: the box's closest point to the centre lies within the radius.
bool SphereTouchesCluster( float3 center, float radius, ClusterBounds cluster ) {
    float3 outside = max( abs( center - cluster.mCenter.xyz ) - cluster.mHalfSize.xyz, 0.0 );
    return dot( outside, outside ) <= radius * radius;
}
