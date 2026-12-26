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

// Per-cluster lists of whatever pixels look up by cluster ( ClusterLists.hh ): one range per cluster
// into a shared pool of item numbers, so an empty cluster costs eight bytes and a full one what it
// holds. They are built from the items' side: each item looks only at the clusters around it.
//
//   Count     one lane per item and depth slice adds one to every cluster the item touches
//   Allocate  one lane per cluster takes its range of the pool and starts counting anew
//   Fill      the first pass again, writing the item's number into the range
//   Sort      where order matters ( decals ), one lane per cluster
//
// When the pool is too small, ranges past its end stay unread for a frame, and it grows.

#pragma once

#include "BufferReference.slang"
#include "Camera_Helpers.slang"
#include "ClusterGrid_Helpers.slang"

static const uint kClusterListGroupSize = 64;

// ClusterLists::Parameters.
struct ClusterListParameters {
    uint64_t mLists;     // ClusterRange per cluster
    uint64_t mIndices;   // the pool
    uint64_t mStatistics;// ClusterListStatistics' words
    uint64_t mBounds;    // ClusterBounds per cluster
    uint64_t mCamera;
    uint64_t mItems;     // what the binning shader reads its items from
    uint4 mGrid;         // clusters across, down and in depth, and all of them
    uint mItemCount;
    uint mCapacity;      // item numbers the pool holds
    uint mIsFilling;     // 0 in the counting pass
};

static const uint kClusterStatisticNeeded = 0;// item numbers all lists hold together
static const uint kClusterStatisticMost = 1;  // the longest list
static const uint kClusterStatisticCount = 2;

struct ClusterRange {
    uint mFirst;
    uint mCount;
};

// The part of a cluster's range that the pool holds.
ClusterRange LoadClusterRange( uint64_t lists, uint capacity, uint cluster ) {
    ClusterRange range = LoadBufferValue<ClusterRange>( lists, cluster * sizeof( ClusterRange ) );
    range.mCount = min( range.mCount, capacity - min( range.mFirst, capacity ) );
    return range;
}

// How many items reach a cluster, stored or not.
uint LoadClusterItemTotal( uint64_t lists, uint cluster ) {
    return LoadBufferValue<ClusterRange>( lists, cluster * sizeof( ClusterRange ) ).mCount;
}

uint LoadClusterItem( uint64_t indices, uint slot ) {
    return LoadBufferValue<uint>( indices, slot * sizeof( uint ) );
}

interface IClusterItem {
    // A box around the item in view space.
    float3 GetCenter();
    float3 GetExtent();

    bool Touches( ClusterBounds cluster );
};

// The tiles that a view-space box may touch between two depths: its corners projected at both.
uint4 GetClusterTileRange( float4x4 projection, float2 low, float2 high, float2 depths, uint2 tiles ) {
    float2 minimum = float2( 1e30 );
    float2 maximum = float2( -1e30 );

    for ( uint corner = 0; corner < 8; ++corner ) {
        float2 point = float2( ( corner & 1 ) != 0 ? high.x : low.x, ( corner & 2 ) != 0 ? high.y : low.y );
        float4 clip = mul( projection, float4( point, -( ( corner & 4 ) != 0 ? depths.y : depths.x ), 1.0 ) );
        float2 screen = clip.xy / clip.w * float2( 0.5, -0.5 ) + 0.5;
        minimum = min( minimum, screen );
        maximum = max( maximum, screen );
    }

    // A box that only touches a tile's edge counts for both tiles.
    static const float kEdge = 1e-3;
    float4 range = float4( minimum, maximum ) * float2( tiles ).xyxy + float4( -kEdge, -kEdge, kEdge, kEdge );
    return uint4( clamp( range, 0.0, float2( tiles ).xyxy - 1.0 ) );
}

void AddClusterItem( ClusterListParameters parameters, uint cluster, uint item ) {
    uint slot = InterlockedAddBufferUint( parameters.mLists, cluster * sizeof( ClusterRange ) + sizeof( uint ), 1 );
    if ( parameters.mIsFilling == 0 ) {
        return;
    }

    slot += LoadRWBufferValue<uint>( parameters.mLists, cluster * sizeof( ClusterRange ) );
    if ( slot < parameters.mCapacity ) {
        StoreBufferValue<uint>( parameters.mIndices, slot * sizeof( uint ), item );
    }
}

// The clusters an item touches in one slice.
void BinClusterItem<T : IClusterItem>( ClusterListParameters parameters, CameraInfo camera, T item, uint index, uint slice ) {
    uint3 grid = parameters.mGrid.xyz;
    float3 center = item.GetCenter();
    float3 extent = item.GetExtent();

    // The camera looks down -Z: depth is -z.
    float2 depths = float2( max( GetClusterSliceDepth( slice, grid.z, camera.mPlanes.xy ), -( center.z + extent.z ) ),
        min( GetClusterSliceDepth( slice + 1, grid.z, camera.mPlanes.xy ), -( center.z - extent.z ) ) );
    if ( depths.x > depths.y ) {
        return;
    }

    uint4 range = GetClusterTileRange( camera.mProjection, center.xy - extent.xy, center.xy + extent.xy, depths, grid.xy );
    for ( uint y = range.y; y <= range.w; ++y ) {
        for ( uint x = range.x; x <= range.z; ++x ) {
            uint cluster = GetClusterIndex( uint2( x, y ), slice, grid );
            if ( item.Touches( LoadClusterBounds( parameters.mBounds, cluster ) ) ) {
                AddClusterItem( parameters, cluster, index );
            }
        }
    }
}
