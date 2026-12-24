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

// Turns every grass description's tile count into the size of its placement dispatch, and its
// expected blades into a density budget: more than there is room for thins the whole field evenly.

#include "base/Memory_Helpers.slang"
#include "base/Grass_Shared.slang"

struct Parameters {
    Pointer mDescriptions;
    Pointer mArguments; // uint4 per description: the group counts, and one unused.
    uint mCount;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// Counts are estimates, so a tenth of the room is kept free.
static const float kGrassBudgetShare = 0.9;
static const uint kGrassArgumentsGroupSize = 64;

[shader( "compute" )]
[numthreads( kGrassArgumentsGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mCount ) {
        return;
    }

    GrassDescription source = LoadBufferValue<GrassDescription>( parameters.mDescriptions, thread.x * sizeof( GrassDescription ) );
    GrassCounter counter = LoadBufferValue<GrassCounter>( source.mCounter, 0 );

    counter.mTiles = min( counter.mTiles, uint( source.mTiling.y ) );
    counter.mBudget = min( 1, float( source.mRanges.y ) * kGrassBudgetShare / float( max( counter.mRoots, 1u ) ) );
    StoreBufferValue<GrassCounter>( source.mCounter, 0, counter );

    // One row of groups per tile.
    StoreBufferValue<uint4>( parameters.mArguments, thread.x * sizeof( uint4 ), uint4( kGrassTileCandidateCount / kGrassGenerateGroupSize, counter.mTiles, 1, 0 ) );
}
