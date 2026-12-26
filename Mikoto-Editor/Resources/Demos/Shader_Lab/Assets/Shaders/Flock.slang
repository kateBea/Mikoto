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

// Birds that keep together, keep apart and fly the same way as their neighbours. ShaderLabFlock.cs runs the three functions
// in this order, once in each update.

#include "Mikoto.slang"
#include "Bird.slang"

struct Flock {
    Buffer<Bird> before;
    RWBuffer<Bird> after;

    // A grid over the space they fly in: how many birds are in each cell, and which.
    RWBuffer<uint> counts;
    RWBuffer<uint> cells;

    float3 center;
    float3 extent;
    float deltaTime;

    float4 fright; // a place they flee from, and how far away they feel it
    float4 tower;  // x and z of a tower in their way, its radius and its height

    [Range( 0, 10 )] float speed = 7;
    [Range( 0, 5 )] float apart = 2.2;
    [Range( 0, 5 )] float together = 0.7;
    [Range( 0, 5 )] float alike = 1.4;
};
MKT_SHADER_PARAMETERS( Flock, flock );

static const uint3 kGrid = uint3( 20, 8, 14 );
static const uint kCellSize = 24;// birds a cell remembers; more are left alone for a moment
static const float kTurning = 9;

int3 GetCell( float3 position ) {
    const float3 place = ( position - flock.center + flock.extent ) / ( 2 * flock.extent );
    return clamp( int3( floor( place * kGrid ) ), int3( 0 ), int3( kGrid ) - 1 );
}

uint GetCellNumber( int3 cell ) {
    return ( cell.z * kGrid.y + cell.y ) * kGrid.x + cell.x;
}

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void ClearGrid( uint3 id : SV_DispatchThreadID ) {
    if ( id.x < kGrid.x * kGrid.y * kGrid.z ) {
        flock.counts[id.x] = 0;
    }
}

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void FillGrid( uint3 id : SV_DispatchThreadID ) {
    const uint cell = GetCellNumber( GetCell( flock.before[id.x].position ) );
    const uint place = flock.counts.Add( cell, 1 );

    if ( place < kCellSize ) {
        flock.cells[cell * kCellSize + place] = id.x;
    }
}

// What the birds around one of them do to it.
float3 FollowNeighbours( Bird bird, uint self ) {
    float3 middle = float3( 0 );
    float3 way = float3( 0 );
    float3 push = float3( 0 );
    float seen = 0;

    const int3 cell = GetCell( bird.position );

    for ( int z = max( cell.z - 1, 0 ); z <= min( cell.z + 1, int( kGrid.z ) - 1 ); ++z ) {
        for ( int y = max( cell.y - 1, 0 ); y <= min( cell.y + 1, int( kGrid.y ) - 1 ); ++y ) {
            for ( int x = max( cell.x - 1, 0 ); x <= min( cell.x + 1, int( kGrid.x ) - 1 ); ++x ) {
                const uint number = GetCellNumber( int3( x, y, z ) );
                const uint count = min( flock.counts[number], kCellSize );

                for ( uint index = 0; index < count; ++index ) {
                    const uint other = flock.cells[number * kCellSize + index];

                    if ( other == self ) {
                        continue;
                    }

                    const Bird neighbour = flock.before[other];
                    const float3 offset = bird.position - neighbour.position;
                    const float distance = length( offset );

                    if ( distance < 1.6 && distance > 0.0001 ) {
                        middle += neighbour.position;
                        way += neighbour.velocity;
                        push += offset / distance * saturate( 1 - distance / 0.7 );
                        seen += 1;
                    }
                }
            }
        }
    }

    if ( seen == 0 ) {
        return float3( 0 );
    }

    return ( middle / seen - bird.position ) * flock.together + ( way / seen - bird.velocity ) * flock.alike + push * flock.apart * 6;
}

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void Fly( uint3 id : SV_DispatchThreadID ) {
    Bird bird = flock.before[id.x];
    float3 force = FollowNeighbours( bird, id.x );

    // Back to the middle, the more the closer they are to the edge.
    const float3 place = ( bird.position - flock.center ) / flock.extent;
    force -= place * smoothstep( 0.55, 1.0, abs( place ) ) * 26;

    // Around the tower.
    const float2 aside = bird.position.xz - flock.tower.xy;
    const float gap = length( aside ) - flock.tower.z;

    if ( gap < 2.5 && bird.position.y < flock.tower.w + 1 ) {
        force.xz += normalize( aside ) * ( 2.5 - gap ) * 14;
    }

    // Away from what frightens them.
    const float3 away = bird.position - flock.fright.xyz;
    const float distance = length( away );
    force += away / max( distance, 0.01 ) * saturate( 1 - distance / max( flock.fright.w, 0.01 ) ) * 90;

    // A slow wind of their own keeps the flock from settling.
    const float time = GetTime() * 0.31;
    force += float3( sin( time + bird.position.z * 0.21 ), cos( time * 1.7 + bird.position.x * 0.17 ) * 0.4, cos( time * 1.3 + bird.position.x * 0.13 ) ) * 2.4;

    bird.velocity += clamp( force, -60, 60 ) * flock.deltaTime;

    const float pace = max( length( bird.velocity ), 0.001 );
    const float wanted = clamp( pace, flock.speed * 0.6, flock.speed * 1.5 );
    bird.velocity *= lerp( 1, wanted / pace, saturate( kTurning * flock.deltaTime ) );
    bird.position += bird.velocity * flock.deltaTime;

    // They beat their wings faster on the way up.
    bird.beat += flock.deltaTime * ( 9 + clamp( bird.velocity.y, -1.5, 4 ) * 3 );

    flock.after[id.x] = bird;
}
