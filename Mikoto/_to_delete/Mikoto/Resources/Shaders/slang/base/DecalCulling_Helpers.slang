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

// Decal binning in two passes, after Drobot's "Improved Culling for Tiled and Clustered Rendering"
// ( SIGGRAPH 2017, https://advances.realtimerendering.com/s2017/index.html ): the work follows each
// decal's footprint instead of decals x clusters.
//
//   1. Scatter ( DecalCulling_Comp ), one lane per decal: the box's view-space depth range picks the
//      cluster slices it can touch; within them each cluster is tested ( SAT ) and the decal's bit is
//      set in that cluster's mask.
//   2. Compact ( DecalCullingCompact_Comp ), one lane per cluster: the mask's set bits, walked in
//      ascending order, become the cluster's list ( ClusterItems_Helpers ). Records are sorted by
//      sort order, so the lists are too. The count keeps every decal that touched the cluster, even
//      past the list's capacity, so the heatmap can show clusters that overflowed.
//
// The masks are cleared before the scatter ( DecalCullingClear_Comp ).

#pragma once

#include "BufferReference.slang"
#include "Decal_Helpers.slang"

static const uint kDecalMaskBits = 32;
// The most decals a frame keeps ( kMaxDecals in DecalModule.hh ).
static const uint kDecalMaxCount = 4096;
static const uint kDecalMaskWords = ( kDecalMaxCount + kDecalMaskBits - 1 ) / kDecalMaskBits;
static const uint kDecalCullingGroupSize = 64;

// The binning's statistics, one word each ( DecalClusterStatistic in DecalModule.hh ), read back
// for the Stats panel: the most decals that touched one cluster, and the clusters that kept only
// kDecalMaxPerCluster of theirs.
static const uint kDecalStatMostInCluster = 0;
static const uint kDecalStatFullClusters = 1;
static const uint kDecalStatCount = 2;

struct DecalCullingParams {
    uint64_t mClusters;// the light clusters: ClusterHeader bounds
    uint64_t mCamera;
    uint64_t mFrame;   // DecalFrame
    uint64_t mMasks;   // kDecalMaskWords words per cluster
    uint64_t mStats;   // kDecalStatCount words
    uint mClusterCount;
    uint mDecalCount;
};

uint GetDecalMaskOffset( uint cluster, uint word ) {
    return ( cluster * kDecalMaskWords + word ) * sizeof( uint );
}
