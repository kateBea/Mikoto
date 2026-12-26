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

// Hands a step's smoke to the next one, and to every view: packed voxels, and how dense each brick gets.

#include "base/SmokeSimulation.slang"

groupshared uint brickMaximum;

static const float kMaximumSteps = 65535.0;

[shader( "compute" )]
[numthreads( kSmokeBrickSide, kSmokeBrickSide, kSmokeBrickSide )]
void main( uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID, uint order : SV_GroupIndex ) {
    if ( order == 0 ) {
        brickMaximum = 0;
    }

    GroupMemoryBarrierWithGroupSync();

    SmokeSimulationFrame frame = LoadSmokeFrame();
    int3 cell = int3( GetActiveSmokeCell( frame, group.x, thread ) );
    float2 smoke = LoadSmokeField( frame, parameters.mSmoke, cell ).xy;
    smokeOutputs[parameters.mOutput][uint3( cell )] = float4( smoke, 0.0, 0.0 );

    // Two voxels share a word: the even one writes both.
    uint index = GetSmokeVoxelIndex( frame.mBricks.xyz, uint3( cell ) );

    if ( ( index & 1u ) == 0 ) {
        float2 next = LoadSmokeField( frame, parameters.mSmoke, cell + int3( 1, 0, 0 ) ).xy;
        StoreBufferValue<uint>( parameters.mVoxels, frame.mCounts.z + ( index >> 1u ) * sizeof( uint ), PackSmoke( smoke.x, smoke.y ) | PackSmoke( next.x, next.y ) << 16u );
    }

    // Filtering reaches one voxel into the neighbours.
    int3 last = int3( kSmokeBrickSide ) - 1;
    int3 low = select( int3( thread ) == 0, int3( -1 ), int3( 0 ) );
    int3 high = select( int3( thread ) == last, int3( 1 ), int3( 0 ) );
    float highest = 0.0;

    for ( int z = low.z; z <= high.z; ++z ) {
        for ( int y = low.y; y <= high.y; ++y ) {
            for ( int x = low.x; x <= high.x; ++x ) {
                highest = max( highest, LoadSmokeField( frame, parameters.mSmoke, cell + int3( x, y, z ) ).x );
            }
        }
    }

    // Rounded up: marching and tracking rely on it being no less than any sample.
    InterlockedMax( brickMaximum, uint( ceil( min( highest * 1.02, 1.0 ) * kMaximumSteps ) ) );
    GroupMemoryBarrierWithGroupSync();

    if ( order == 0 ) {
        uint brick = ( index / kSmokeBrickVoxels ) * sizeof( float );
        float maximum = float( brickMaximum ) / kMaximumSteps;
        StoreBufferValue<float>( parameters.mVoxels, frame.mCounts.w + brick, maximum );
        StoreBufferValue<float>( parameters.mState, GetSmokeStateMaxima( frame.mBricks.w ) + brick, maximum );
    }
}
