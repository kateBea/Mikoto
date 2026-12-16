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

// Pass 1 of the decal binning ( base/DecalCulling_Helpers ): one lane per decal.
//
// The decal's view-space depth range [ d0, d1 ] selects the cluster slices it can reach, with the
// slicing the clusters use ( ComputeTileIndex ):
//
//   slice( d ) = floor( ln( d / near ) * S / ln( far / near ) )
//
// Within those slices each cluster is tested against the box: an oriented box ( centre c, half axes
// a_i ) and an axis-aligned one ( centre m, half size h ) are disjoint when some axis L separates them,
//
//   |dot( c - m, L )| > sum_i |dot( a_i, L )| + dot( h, |L| )
//
// Testing the three view axes and the box's three axes ( of the fifteen of the full separating axis
// theorem, the edge cross products are left out ) keeps a few boxes that only nearly touch: shading
// rejects their pixels exactly. Ericson, Real-Time Collision Detection, 4.4.1.

#pragma once

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/ClusteringLights_Helpers.slang"
#include "base/DecalCulling_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( DecalCullingParams, parameters );

// Half the box's extent along L: sum_i |dot( a_i, L )|.
float GetDecalExtent( float3 axes[3], float3 axis ) {
    return abs( dot( axes[0], axis ) ) + abs( dot( axes[1], axis ) ) + abs( dot( axes[2], axis ) );
}

bool DecalTouchesCluster( float3 center, float3 axes[3], float3 extent, float3 clusterCenter, float3 clusterHalf ) {
    float3 offset = center - clusterCenter;

    if ( any( abs( offset ) > extent + clusterHalf ) ) {
        return false;
    }

    for ( uint i = 0; i < 3; ++i ) {
        float3 axis = axes[i];
        if ( dot( axis, axis ) <= 0.0 ) {
            continue;
        }

        if ( abs( dot( offset, axis ) ) > GetDecalExtent( axes, axis ) + dot( clusterHalf, abs( axis ) ) ) {
            return false;
        }
    }

    return true;
}

uint GetDepthSlice( float depth, float nearZ, float farZ, float slices ) {
    return uint( clamp( floor( log( max( depth, nearZ ) / nearZ ) * slices / log( farZ / nearZ ) ), 0.0, slices - 1.0 ) );
}

[shader( "compute" )]
[numthreads( kDecalCullingGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = thread.x;
    if ( index >= parameters.mDecalCount ) {
        return;
    }

    DecalFrame frame = LoadDecalFrame( parameters.mFrame );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    DecalRecord decal = LoadDecalRecord( frame, index );

    float3 center = mul( camera.mViewMatrix, float4( decal.mCenter.xyz, 1.0 ) ).xyz;
    float3 axes[3];
    for ( uint i = 0; i < 3; ++i ) {
        axes[i] = mul( camera.mViewMatrix, float4( decal.mHalfAxes[i].xyz, 0.0 ) ).xyz;
    }
    float3 extent = abs( axes[0] ) + abs( axes[1] ) + abs( axes[2] );

    // The camera looks down -Z: depth is -z.
    float nearZ = max( camera.mPlanes.x, 1e-4 );
    float farZ = max( camera.mPlanes.y, nearZ + 1e-4 );
    float nearest = -( center.z + extent.z );
    float farthest = -( center.z - extent.z );
    if ( farthest < nearZ || nearest > farZ ) {
        return;
    }

    uint3 grid = uint3( frame.mGridSize.xyz );
    uint firstSlice = GetDepthSlice( nearest, nearZ, farZ, float( grid.z ) );
    uint lastSlice = GetDepthSlice( farthest, nearZ, farZ, float( grid.z ) );
    uint sliceSize = grid.x * grid.y;
    uint word = index / kDecalMaskBits;
    uint bit = 1u << ( index % kDecalMaskBits );

    for ( uint slice = firstSlice; slice <= lastSlice; ++slice ) {
        for ( uint tile = 0; tile < sliceSize; ++tile ) {
            uint cluster = slice * sliceSize + tile;
            if ( cluster >= parameters.mClusterCount ) {
                break;
            }

            ClusterHeader bounds = LoadClusterHeader( parameters.mClusters, cluster );
            float3 clusterCenter = ( bounds.mMinPoint.xyz + bounds.mMaxPoint.xyz ) * 0.5;
            float3 clusterHalf = ( bounds.mMaxPoint.xyz - bounds.mMinPoint.xyz ) * 0.5;

            if ( DecalTouchesCluster( center, axes, extent, clusterCenter, clusterHalf ) ) {
                InterlockedOrBufferUint( parameters.mMasks, GetDecalMaskOffset( cluster, word ), bit );
            }
        }
    }
}
