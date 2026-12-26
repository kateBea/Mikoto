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

// How paths fill the radiance cache, and end in it.

#pragma once

#include "RadianceCache.slang"

// A bounce that left its vertex with solid-angle density p covers about 1/p steradians, a disk of
// radius t / sqrt( π p ) at distance t. The cache stands in for the rest of the path only where that
// footprint covers a voxel, so it never shows its own blocks ( SHaRC's cone test, written for any
// lobe ). A delta bounce ( p = 0 ) never qualifies.
bool CoversRadianceCacheVoxel( RadianceCacheFrame frame, float3 position, float distance, float bouncePdf ) {
    if ( bouncePdf <= 0.0 ) {
        return false;
    }

    return distance * rsqrt( PI * bouncePdf ) >= GetHashGridVoxelSize( GetRadianceCacheGrid( frame ), position );
}

// What the cache does for the path being traced: nothing, fill it ( RadianceCache_Comp's update
// paths ), or end paths in it.
static const uint kRadianceCacheOff = 0;
static const uint kRadianceCacheUpdate = 1;
static const uint kRadianceCacheQuery = 2;
static uint gRadianceCacheMode = kRadianceCacheOff;

// An update path records its first kRadianceCacheUpdateVertices surfaces; past them it ends in the
// cache where it can, so light keeps bouncing through it frame after frame ( SHaRC's resampling ).
static const uint kRadianceCacheUpdateVertices = 3;

struct RadianceCachePath {
    uint mSlots[kRadianceCacheUpdateVertices];
    SampledSpectrum mThroughput[kRadianceCacheUpdateVertices];
    SampledSpectrum mRadianceBefore[kRadianceCacheUpdateVertices];
    uint mCount;
};

/** What paths of this frame do with the cache. A frame that clears it finds nothing there. */
uint GetFrameRadianceCacheMode() {
    bool hasCache = Parameters.mRadianceCache != 0 && LoadRadianceCacheFrame( Parameters.mRadianceCache ).mReset == 0;
    return hasCache ? kRadianceCacheQuery : kRadianceCacheOff;
}
