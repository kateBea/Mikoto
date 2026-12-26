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

// Gives every cluster that has items its range of the pool ( base/ClusterLists_Helpers ), and starts
// its count anew for the pass that fills it. Where a range lies doesn't matter, so clusters take the
// next free place instead of summing up everything before them.

#include "base/Base.slang"
#include "base/ClusterLists_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ClusterListParameters, parameters );

[shader( "compute" )]
[numthreads( kClusterListGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mGrid.w ) {
        return;
    }

    uint offset = thread.x * sizeof( ClusterRange );
    uint count = LoadRWBufferValue<ClusterRange>( parameters.mLists, offset ).mCount;
    if ( count == 0 ) {
        return;
    }

    ClusterRange range = { InterlockedAddBufferUint( parameters.mStatistics, kClusterStatisticNeeded * sizeof( uint ), count ), 0 };
    StoreBufferValue<ClusterRange>( parameters.mLists, offset, range );
    InterlockedMaxBufferUint( parameters.mStatistics, kClusterStatisticMost * sizeof( uint ), count );
}
