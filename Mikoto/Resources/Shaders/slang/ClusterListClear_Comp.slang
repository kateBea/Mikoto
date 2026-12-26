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

// Empties every cluster's list before a frame's items are counted ( base/ClusterLists_Helpers ). The
// first lanes clear the statistics.

#include "base/Base.slang"
#include "base/ClusterLists_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ClusterListParameters, parameters );

[shader( "compute" )]
[numthreads( kClusterListGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x < kClusterStatisticCount ) {
        StoreBufferValue<uint>( parameters.mStatistics, thread.x * sizeof( uint ), 0 );
    }

    if ( thread.x < parameters.mGrid.w ) {
        ClusterRange empty = { 0, 0 };
        StoreBufferValue<ClusterRange>( parameters.mLists, thread.x * sizeof( ClusterRange ), empty );
    }
}
