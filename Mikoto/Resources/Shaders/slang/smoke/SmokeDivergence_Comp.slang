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

// How much more gas leaves a cell than enters it, in cells of metres per second.

#include "base/SmokeSimulation.slang"

[shader( "compute" )]
[numthreads( kSmokeBrickSide, kSmokeBrickSide, kSmokeBrickSide )]
void main( uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID ) {
    SmokeSimulationFrame frame = LoadSmokeFrame();
    int3 cell = int3( GetActiveSmokeCell( frame, group.x, thread ) );
    float3 low = LoadSmokeField( frame, parameters.mVelocity, cell ).xyz;
    float3 high = float3( LoadSmokeField( frame, parameters.mVelocity, cell + int3( 1, 0, 0 ) ).x, LoadSmokeField( frame, parameters.mVelocity, cell + int3( 0, 1, 0 ) ).y,
        LoadSmokeField( frame, parameters.mVelocity, cell + int3( 0, 0, 1 ) ).z );
    float3 difference = high - low;
    smokeOutputs[parameters.mOutput][uint3( cell )] = float4( difference.x + difference.y + difference.z, 0.0, 0.0, 0.0 );
}
