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

// Pass 2 of the decal binning ( base/DecalCulling_Helpers ): one lane per cluster turns its mask into
// its list, walking the set bits from the lowest, so indices come out in sort order. The count is
// every decal that touched the cluster ( countbits of the mask ); the list keeps the first
// kDecalMaxPerCluster and shading clamps the count to them. The statistics keep the largest count and
// how many clusters went over.

#pragma once

#include "base/Base.slang"
#include "base/DecalCulling_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( DecalCullingParams, parameters );

[shader( "compute" )]
[numthreads( kDecalCullingGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint cluster = thread.x;
    if ( cluster >= parameters.mClusterCount ) {
        return;
    }

    DecalFrame frame = LoadDecalFrame( parameters.mFrame );
    uint usedWords = ( parameters.mDecalCount + kDecalMaskBits - 1 ) / kDecalMaskBits;
    uint total = 0;

    for ( uint word = 0; word < usedWords; ++word ) {
        uint mask = LoadBufferValue<uint>( parameters.mMasks, GetDecalMaskOffset( cluster, word ) );

        while ( mask != 0 ) {
            uint bit = firstbitlow( mask );
            mask &= mask - 1u;

            if ( total < kDecalMaxPerCluster ) {
                StoreClusterItem( frame.mClusters, kDecalMaxPerCluster, cluster, total, word * kDecalMaskBits + bit );
            }
            ++total;
        }
    }

    StoreClusterItemCount( frame.mClusters, kDecalMaxPerCluster, cluster, total );

    if ( total > 0 ) {
        InterlockedMaxBufferUint( parameters.mStats, kDecalStatMostInCluster * sizeof( uint ), total );
    }

    if ( total > kDecalMaxPerCluster ) {
        InterlockedAddBufferUint( parameters.mStats, kDecalStatFullClusters * sizeof( uint ), 1u );
    }
}
