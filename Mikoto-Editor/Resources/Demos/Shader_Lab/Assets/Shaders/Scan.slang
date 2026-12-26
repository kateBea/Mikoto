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

// A laser scanner. Every thread sends one ray through the scene and remembers where it ended. Needs a graphics card that
// traces rays.

#include "Mikoto.slang"

struct Scan {
    RayScene scene;
    RWBuffer<float4> points;// where, and when; a time below zero is no point
    uint first;             // the points are a ring: the oldest go first
    uint rayCount;
    uint capacity;
    float3 origin;
    float turn;      // where the scanner looks, in radians
    float swept;     // how far it turned since the last time
    float range = 60;
};
MKT_SHADER_PARAMETERS( Scan, scan );

float Halton( uint index, uint base ) {
    float result = 0;
    float share = 1;

    while ( index > 0 ) {
        share /= base;
        result += share * ( index % base );
        index /= base;
    }

    return result;
}

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void Sweep( uint3 id : SV_DispatchThreadID ) {
    if ( id.x >= scan.rayCount ) {
        return;
    }

    const uint number = scan.first + id.x;
    const float around = scan.turn - scan.swept * Halton( number % 4096 + 1, 2 );
    const float height = lerp( -1.35, 0.45, Halton( number % 4096 + 1, 3 ) );
    const float3 direction = float3( cos( height ) * sin( around ), sin( height ), cos( height ) * cos( around ) );
    const RayHit hit = scan.scene.Trace( scan.origin, direction, scan.range, 0.5 );

    scan.points[number % scan.capacity] = float4( hit.position, hit.hit ? GetTime() : -1 );
}
