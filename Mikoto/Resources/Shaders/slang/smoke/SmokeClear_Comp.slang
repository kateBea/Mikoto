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

// Empties the fields of bricks that fell asleep, or of the whole box when a simulation begins.

#include "base/SmokeSimulation.slang"

static const uint kClearAll = 1;

[shader( "compute" )]
[numthreads( kSmokeBrickSide, kSmokeBrickSide, kSmokeBrickSide )]
void main( uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID, uint3 everywhere : SV_DispatchThreadID ) {
    SmokeSimulationFrame frame = LoadSmokeFrame();
    uint3 cell = parameters.mStage == kClearAll ? everywhere : GetListedSmokeCell( frame, GetSmokeAsleepList( frame.mBricks.w ), group.x, thread );

    smokeOutputs[parameters.mOutput][cell] = float4( 0.0 );
    smokeOutputs[parameters.mOutputB][cell] = float4( 0.0 );
    smokeOutputs[parameters.mOutputC][cell] = float4( 0.0 );
    smokeOutputs[parameters.mOutputD][cell] = float4( 0.0 );
    smokeOutputs[parameters.mOutputE][cell] = float4( 0.0 );
    smokeOutputs[parameters.mOutputF][cell] = float4( 0.0 );
    smokePressures[parameters.mOutputG][cell] = 0.0;

    uint index = GetSmokeVoxelIndex( frame.mBricks.xyz, cell );

    if ( ( index & 1u ) == 0 ) {
        StoreBufferValue<uint>( parameters.mVoxels, frame.mCounts.z + ( index >> 1u ) * sizeof( uint ), 0u );
    }

    if ( all( cell % kSmokeBrickSide == 0 ) ) {
        StoreBufferValue<float>( parameters.mVoxels, frame.mCounts.w + GetSmokeBrickIndex( frame.mBricks.xyz, cell / kSmokeBrickSide ) * sizeof( float ), 0.0 );
    }
}
