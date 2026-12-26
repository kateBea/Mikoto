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

// How the gas turns in each cell: w = curl( u ), and |w| in the last channel.

#include "base/SmokeSimulation.slang"

float3 LoadMiddleVelocity( SmokeSimulationFrame frame, int3 cell ) {
    float3 low = LoadSmokeField( frame, parameters.mVelocity, cell ).xyz;
    return 0.5 * ( low + float3( LoadSmokeField( frame, parameters.mVelocity, cell + int3( 1, 0, 0 ) ).x,
        LoadSmokeField( frame, parameters.mVelocity, cell + int3( 0, 1, 0 ) ).y, LoadSmokeField( frame, parameters.mVelocity, cell + int3( 0, 0, 1 ) ).z ) );
}

[shader( "compute" )]
[numthreads( kSmokeBrickSide, kSmokeBrickSide, kSmokeBrickSide )]
void main( uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID ) {
    SmokeSimulationFrame frame = LoadSmokeFrame();
    int3 cell = int3( GetActiveSmokeCell( frame, group.x, thread ) );
    float3 dx = LoadMiddleVelocity( frame, cell + int3( 1, 0, 0 ) ) - LoadMiddleVelocity( frame, cell - int3( 1, 0, 0 ) );
    float3 dy = LoadMiddleVelocity( frame, cell + int3( 0, 1, 0 ) ) - LoadMiddleVelocity( frame, cell - int3( 0, 1, 0 ) );
    float3 dz = LoadMiddleVelocity( frame, cell + int3( 0, 0, 1 ) ) - LoadMiddleVelocity( frame, cell - int3( 0, 0, 1 ) );
    float3 curl = float3( dy.z - dz.y, dz.x - dx.z, dx.y - dy.x ) * ( 0.5 / frame.mStep.y );
    smokeOutputs[parameters.mOutput][uint3( cell )] = float4( curl, length( curl ) );
}
