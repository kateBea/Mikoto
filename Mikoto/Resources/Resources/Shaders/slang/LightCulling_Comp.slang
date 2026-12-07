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

// Assign lights to view-space clusters. A group shares the bounds tests, then
// publishes either a compact light list or an exact dense-cluster membership mask.

#pragma once

static const uint kLocalSize = 128;

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/ClusteringLights_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_STRUCTURED_SRV srvBuffers;
MKT_DECLARE_STRUCTURED_UAV uavBuffers;

struct ClusteredParams {
    float4 mGridSize;

    BufferReference<LightInfo> mLightsPtr;
    RWBufferReference<Cluster> mClustersPtr;
    BufferReference<CameraInfo> mCameraPtr;

    uint mClusterCount;
    uint mActiveLightCount;
};

MKT_DECLARE_PUSH_CONSTANT( ClusteredParams, parameters );

bool IsLightVisibleToCluster( LightInfo light, ClusterHeader cluster, float4x4 view ) {
    if ( light.mIntensity <= 0 ) {
        return false;
    }
    bool visible = false;
    switch ( light.mActiveLightType ) {
        case LIGHT_TYPE_POINT:
            visible = SphereAABBIntersection(
                mul( view, float4( light.mPosition.xyz, 1.0 ) ).xyz,
                max( light.mRadius, 0.0 ), cluster.mMinPoint.xyz, cluster.mMaxPoint.xyz );
            break;

        case LIGHT_TYPE_AREA: {
            RasterAreaShape shape = (RasterAreaShape)uint( light.mPosition.w );
            float extent = shape == RasterAreaShape::eRectangle ? length( float2( light.mAreaAxisX.w, light.mAreaAxisY.w ) ) :
                ( shape == RasterAreaShape::eTube ? light.mAreaAxisX.w : 0.0 ) + light.mPadding;
            float3 center = mul( view, float4( light.mPosition.xyz, 1.0 ) ).xyz;
            visible = SphereAABBIntersection( center, light.mRadius + extent, cluster.mMinPoint.xyz, cluster.mMaxPoint.xyz );
            break;
        }

        case LIGHT_TYPE_SPOT:
            visible = TestSpotAABB( light, cluster, view );
            break;

        case LIGHT_TYPE_DIRECTIONAL:
            // All clusters are affected by directional light
            // Reconsider for clusters where there is no geometry
            visible = true;
            break;

        default:
            break;
    }
    return visible;
}

// Small light sets fit in the index list without overflow. One lane per cluster
// avoids paying a whole workgroup and its barriers for just a handful of lights.
void BuildSmallClusterLightList( uint clusterIndex ) {
    if ( clusterIndex >= parameters.mClusterCount ) {
        return;
    }
    CameraInfo camera = parameters.mCameraPtr[0];
    uint64_t address = parameters.mClustersPtr.address;
    uint offset = clusterIndex * sizeof( Cluster );
    ClusterHeader cluster = LoadRWBufferValue<ClusterHeader>( address, offset );
    cluster.mCount = 0;
    cluster.mPadding[0] = 0;
    for ( uint lightIndex = 0; lightIndex < parameters.mActiveLightCount; ++lightIndex ) {
        if ( IsLightVisibleToCluster( parameters.mLightsPtr[lightIndex], cluster, camera.mViewMatrix ) ) {
            StoreBufferValue<uint>( address,
                offset + sizeof( ClusterHeader ) + cluster.mCount * sizeof( uint ), lightIndex );
            ++cluster.mCount;
        }
    }
    StoreBufferValue<ClusterHeader>( address, offset, cluster );
}

// Cooperative per-cell light testing follows the Forward+ compute shader:
// https://www.3dgep.com/forward-plus/#Light_Culling_Compute_Shader
// Keep Mikoto's 3D clusters instead of depth-bounded 2D tiles so transparent
// surfaces and fog can use the same lists. Dense cells use an in-place bitmask;
// they must never fall back to evaluating the entire scene light list per pixel.
groupshared uint clusterLightMasks[kClusterLightStorageWords];
groupshared uint clusterLightOffsets[kLocalSize];
groupshared uint clusterLightCount;

[shader( "compute" )]
[numthreads( kLocalSize, 1, 1 )]
void main( uint3 groupID : SV_GroupID, uint threadIndex : SV_GroupIndex ) {
    // This dispatch-wide choice matches PrepassModule's workgroup count. No
    // invocation on the small-list path reaches a cooperative-path barrier.
    if ( parameters.mActiveLightCount <= kLocalSize ) {
        BuildSmallClusterLightList( groupID.x * kLocalSize + threadIndex );
        return;
    }
    uint clusterIndex = groupID.x;
    // The branch is group-uniform; no lane leaves a live group barrier behind.
    if ( clusterIndex >= parameters.mClusterCount ) {
        return;
    }

    CameraInfo camera = parameters.mCameraPtr[0];
    BufferReference<LightInfo> lights = parameters.mLightsPtr;
    uint64_t clusterAddress = parameters.mClustersPtr.address;
    uint recordOffset = clusterIndex * sizeof( Cluster );
    ClusterHeader cluster = LoadRWBufferValue<ClusterHeader>( clusterAddress, recordOffset );
    uint wordCount = ( parameters.mActiveLightCount + kClusterLightMaskBits - 1 ) / kClusterLightMaskBits;
    uint wordsPerThread = ( wordCount + kLocalSize - 1 ) / kLocalSize;
    uint firstWord = threadIndex * wordsPerThread;
    uint lastWord = min( firstWord + wordsPerThread, wordCount );
    uint visibleCount = 0;

    // Contiguous word ranges keep sparse indices in ascending light order.
    // The partial final word starts at zero, including after the light set shrinks.
    for ( uint wordIndex = firstWord; wordIndex < lastWord; ++wordIndex ) {
        uint mask = 0;
        uint firstLight = wordIndex * kClusterLightMaskBits;
        uint lastLight = min( firstLight + kClusterLightMaskBits, parameters.mActiveLightCount );
        for ( uint lightIndex = firstLight; lightIndex < lastLight; ++lightIndex ) {
            if ( IsLightVisibleToCluster( lights[lightIndex], cluster, camera.mViewMatrix ) ) {
                mask |= 1u << ( lightIndex - firstLight );
            }
        }
        clusterLightMasks[wordIndex] = mask;
        visibleCount += countbits( mask );
    }
    clusterLightOffsets[threadIndex] = visibleCount;
    GroupMemoryBarrierWithGroupSync();

    if ( threadIndex == 0 ) {
        // Only the small lane-count array is scanned serially. Light tests and
        // global writes stay cooperative, with no global append-counter contention.
        uint count = 0;
        for ( uint laneIndex = 0; laneIndex < kLocalSize; ++laneIndex ) {
            uint laneCount = clusterLightOffsets[laneIndex];
            clusterLightOffsets[laneIndex] = count;
            count += laneCount;
        }
        clusterLightCount = count;
        cluster.mCount = count;
        cluster.mPadding[0] = count > MAX_LIGHT_CLUSTERS ? 1 : 0;
        StoreBufferValue<ClusterHeader>( clusterAddress, recordOffset, cluster );
    }
    GroupMemoryBarrierWithGroupSync();

    uint outputIndex = clusterLightOffsets[threadIndex];
    for ( uint wordIndex = firstWord; wordIndex < lastWord; ++wordIndex ) {
        uint mask = clusterLightMasks[wordIndex];
        if ( clusterLightCount > MAX_LIGHT_CLUSTERS ) {
            StoreBufferValue<uint>( clusterAddress, recordOffset + sizeof( ClusterHeader ) + wordIndex * sizeof( uint ), mask );
        } else {
            while ( mask != 0 ) {
                uint lightIndex = wordIndex * kClusterLightMaskBits + uint( firstbitlow( mask ) );
                StoreBufferValue<uint>( clusterAddress, recordOffset + sizeof( ClusterHeader ) + outputIndex * sizeof( uint ), lightIndex );
                ++outputIndex;
                mask &= mask - 1;
            }
        }
    }
}
