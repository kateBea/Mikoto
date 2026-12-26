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

// The lights of the scene, for everything that shades a point. A view's light grid
// ( LightCulling_Comp ) knows which lights reach which part of the picture; the camera record
// points at it, so any shader that has the camera can ask:
//
//   LightIterator lights = GetLights( camera, viewPosition, fragCoord );
//   LightInfo light;
//   while ( GetNextLight( lights, world, light ) ) { ... }

#pragma once

#include "Camera_Helpers.slang"
#include "ClusterLists_Helpers.slang"
#include "Memory_Helpers.slang"
#include "PunctualLighting_Helpers.slang"

// LightGridFrame in PrepassModule.hh. The suns come first in the light list, then every other
// light that reaches into the view, then those that only a wider capture of the view can see.
struct LightGridFrame {
    uint64_t mLists;  // ClusterRange per cluster
    uint64_t mIndices;// the pool the ranges lie in
    uint64_t mReaches;// LightReach per light
    uint64_t mDetails;// LightDetails per light
    uint4 mGrid;      // clusters across, down and in depth, and all of them
    uint mSunCount;   // no cluster lists them: they reach everywhere
    uint mViewCount;  // suns and lights in the view
    uint mLightCount; // all of them
    uint mCapacity;   // light numbers the pool holds
};

struct LightIterator {
    uint64_t mReaches;
    uint64_t mDetails;
    uint64_t mIndices;

    // Lights [ mNext, mEnd ) of the list first, then those named by the pool's [ mSlot, mSlotEnd ).
    uint mNext;
    uint mEnd;
    uint mSlot;
    uint mSlotEnd;
};

// Lights [ first, end ) of the list, whatever they reach.
LightIterator GetLightRange( LightGridFrame grid, uint first, uint end ) {
    LightIterator iterator = ( LightIterator )0;
    iterator.mReaches = grid.mReaches;
    iterator.mDetails = grid.mDetails;
    iterator.mNext = first;
    iterator.mEnd = end;
    return iterator;
}

// The cluster a point of the view lies in; fragCoord is its pixel position.
uint GetLightCluster( LightGridFrame grid, CameraInfo camera, float3 viewPosition, float4 fragCoord ) {
    return GetPixelCluster( grid.mGrid.xyz, camera.mPlanes.xy, camera.mScreenDimensions.xy, viewPosition, fragCoord.xy );
}

// The lights that can reach a point of the view: the suns, then its cluster's.
LightIterator GetLights( CameraInfo camera, float3 viewPosition, float4 fragCoord ) {
    if ( camera.mLights == 0 ) {
        return ( LightIterator )0;
    }

    LightGridFrame grid = LoadBufferValue<LightGridFrame>( camera.mLights, 0 );
    LightIterator iterator = GetLightRange( grid, 0, grid.mSunCount );
    ClusterRange range = LoadClusterRange( grid.mLists, grid.mCapacity, GetLightCluster( grid, camera, viewPosition, fragCoord ) );
    iterator.mIndices = grid.mIndices;
    iterator.mSlot = range.mFirst;
    iterator.mSlotEnd = range.mFirst + range.mCount;

    return iterator;
}

// Every light, for points the grid doesn't cover: water's refraction captures see more than the view.
LightIterator GetAllLights( CameraInfo camera ) {
    if ( camera.mLights == 0 ) {
        return ( LightIterator )0;
    }

    LightGridFrame grid = LoadBufferValue<LightGridFrame>( camera.mLights, 0 );
    return GetLightRange( grid, 0, grid.mLightCount );
}

// The suns alone.
LightIterator GetSuns( CameraInfo camera ) {
    if ( camera.mLights == 0 ) {
        return ( LightIterator )0;
    }

    LightGridFrame grid = LoadBufferValue<LightGridFrame>( camera.mLights, 0 );
    return GetLightRange( grid, 0, grid.mSunCount );
}

// The next light that reaches the point; false after the last one.
bool GetNextLight( inout LightIterator iterator, float3 world, out LightInfo light ) {
    light = ( LightInfo )0;

    while ( iterator.mNext < iterator.mEnd || iterator.mSlot < iterator.mSlotEnd ) {
        uint index = iterator.mNext;

        if ( index < iterator.mEnd ) {
            ++iterator.mNext;
        }
        else {
            index = LoadClusterItem( iterator.mIndices, iterator.mSlot );
            ++iterator.mSlot;
        }

        LightReach reach = LoadBufferValue<LightReach>( iterator.mReaches, index * sizeof( LightReach ) );

        if ( IsPunctualLightContributing( reach, world ) ) {
            light = CombineLight( reach, LoadBufferValue<LightDetails>( iterator.mDetails, index * sizeof( LightDetails ) ) );
            return true;
        }
    }

    return false;
}
