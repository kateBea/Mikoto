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

// Conway's Game of Life. A cell with three neighbours comes alive, one with two or three stays, every other one dies.

#include "Mikoto.slang"

struct Life {
    Texture before; // red: alive. green: how much of its light is left
    RWTexture after;
    uint seed;
    [Range( 0, 1 )] float density = 0.28;

    // A place where cells are thrown in: its middle and its radius, in cells.
    float3 throwIn;
};
MKT_SHADER_PARAMETERS( Life, life );

float Random( uint2 cell, uint seed ) {
    uint number = cell.x * 1597334677u ^ cell.y * 3812015801u ^ seed * 2798796415u;
    number = ( number ^ ( number >> 15 ) ) * 2246822519u;
    number = ( number ^ ( number >> 13 ) ) * 3266489917u;
    return float( number ^ ( number >> 16 ) ) / 4294967295.0;
}

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void Seed( uint3 id : SV_DispatchThreadID ) {
    const float alive = Random( id.xy, life.seed ) < life.density ? 1 : 0;
    life.after[id.xy] = float4( alive, alive, 0, 1 );
}

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void Step( uint3 id : SV_DispatchThreadID ) {
    const int2 size = int2( life.after.GetSize() );
    const int2 cell = int2( id.xy );
    int neighbours = 0;

    if ( any( cell >= size ) ) {
        return;
    }

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            // What leaves on one side comes in on the other.
            const int2 other = ( cell + int2( x, y ) + size ) % size;
            neighbours += ( x != 0 || y != 0 ) && life.before.Load( other ).r > 0.5 ? 1 : 0;
        }
    }

    const float4 now = life.before.Load( cell );
    bool alive = neighbours == 3 || ( neighbours == 2 && now.r > 0.5 );

    if ( length( float2( cell ) - life.throwIn.xy ) < life.throwIn.z ) {
        alive = Random( id.xy, life.seed ) < 0.5;
    }

    life.after[id.xy] = float4( alive ? 1 : 0, alive ? 1 : now.g * 0.93, 0, 1 );
}
