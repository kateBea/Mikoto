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

// Puts each cluster's items in ascending order ( base/ClusterLists_Helpers ), for kinds whose numbers
// say what lies over what: lanes fill a list in no order of their own. Shell sort with Ciura's gaps
// ( https://oeis.org/A102549 ), in place.

#include "base/Base.slang"
#include "base/ClusterLists_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ClusterListParameters, parameters );

static const uint kGapCount = 9;
static const uint kGaps[kGapCount] = { 1750, 701, 301, 132, 57, 23, 10, 4, 1 };

uint LoadItem( uint slot ) {
    return LoadRWBufferValue<uint>( parameters.mIndices, slot * sizeof( uint ) );
}

[shader( "compute" )]
[numthreads( kClusterListGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mGrid.w ) {
        return;
    }

    ClusterRange range = LoadClusterRange( parameters.mLists, parameters.mCapacity, thread.x );

    for ( uint pass = 0; pass < kGapCount; ++pass ) {
        uint gap = kGaps[pass];

        for ( uint next = gap; next < range.mCount; ++next ) {
            uint item = LoadItem( range.mFirst + next );
            uint slot = next;

            while ( slot >= gap ) {
                uint previous = LoadItem( range.mFirst + slot - gap );
                if ( previous <= item ) {
                    break;
                }
                StoreBufferValue<uint>( parameters.mIndices, ( range.mFirst + slot ) * sizeof( uint ), previous );
                slot -= gap;
            }

            StoreBufferValue<uint>( parameters.mIndices, ( range.mFirst + slot ) * sizeof( uint ), item );
        }
    }
}
