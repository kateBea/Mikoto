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

// Takes the pressure's gradient off the velocity. What is left neither piles up nor thins out.

#include "base/SmokeSimulation.slang"

[shader( "compute" )]
[numthreads( kSmokeBrickSide, kSmokeBrickSide, kSmokeBrickSide )]
void main( uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID ) {
    SmokeSimulationFrame frame = LoadSmokeFrame();
    int3 cell = int3( GetActiveSmokeCell( frame, group.x, thread ) );
    float4 velocity = LoadSmokeField( frame, parameters.mVelocity, cell );
    float own = smokeTextures[parameters.mPressure].Load( int4( cell, 0 ) ).x;

    for ( uint axis = 0; axis < 3 && velocity.w == 0.0; ++axis ) {
        int3 neighbour = cell;
        neighbour[axis] -= 1;
        bool isOutside = neighbour[axis] < 0;

        if ( isOutside || LoadSmokeField( frame, parameters.mVelocity, neighbour ).w == 0.0 ) {
            velocity[axis] -= own - ( isOutside ? 0.0 : smokeTextures[parameters.mPressure].Load( int4( neighbour, 0 ) ).x );
        }
    }

    smokeOutputs[parameters.mOutput][uint3( cell )] = velocity;
}
