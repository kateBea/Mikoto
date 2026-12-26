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

// The pressure that keeps gas from piling up: div( grad p ) = div( u ), solved in place. Cells are colored like a
// chess board; those of one color only read the other, and every step overshoots a little, which spreads
// pressure across the box in few rounds ( successive over-relaxation ).

#include "base/SmokeSimulation.slang"

static const float kOverRelaxation = 1.7;

[shader( "compute" )]
[numthreads( kSmokeBrickSide, kSmokeBrickSide, kSmokeBrickSide )]
void main( uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID ) {
    SmokeSimulationFrame frame = LoadSmokeFrame();
    int3 cell = int3( GetActiveSmokeCell( frame, group.x, thread ) );

    if ( uint( cell.x + cell.y + cell.z ) % 2 != parameters.mStage || LoadSmokeField( frame, parameters.mVelocity, cell ).w > 0.0 ) {
        return;
    }

    RWTexture3D<float> pressures = smokePressures[parameters.mPressure];
    float own = pressures[uint3( cell )];
    float sum = 0.0;

    for ( uint side = 0; side < 6; ++side ) {
        int3 neighbour = cell;
        neighbour[side >> 1u] += ( side & 1u ) != 0 ? 1 : -1;

        // Outside of the box is open air at rest; a collider's wall pushes back as hard as it is pushed.
        if ( all( neighbour >= 0 ) && all( neighbour < int3( GetSmokeCells( frame ) ) ) ) {
            sum += LoadSmokeField( frame, parameters.mVelocity, neighbour ).w > 0.0 ? own : pressures[uint3( neighbour )];
        }
    }

    float balanced = ( sum - smokeTextures[parameters.mDivergence].Load( int4( cell, 0 ) ).x ) / 6.0;
    pressures[uint3( cell )] = lerp( own, balanced, kOverRelaxation );
}
