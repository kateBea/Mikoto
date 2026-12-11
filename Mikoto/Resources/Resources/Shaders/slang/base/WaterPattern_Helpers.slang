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

// Procedural foam breakup and caustics for water, written for Mikoto ( they replace the
// vendored Wicked Engine helpers ). Both are built from one integer hash, so they are
// deterministic on every backend: PCG3D after Jarzynski and Olano, "Hash Functions for GPU
// Rendering", JCGT 2020, as in base/Wind_Helpers.slang.
//
// Foam follows the Sea of Thieves approach ( Ang et al., "The Technical Art of Sea of
// Thieves", SIGGRAPH 2018 Talks ): a coverage value from the simulation ( wave folding, shore,
// persistent coast foam ) is broken up by a cellular texture that drifts with time, and is
// thresholded so foam reads as patches with clean edges instead of a grey veil.

#pragma once

static const float kWaterUnitFromHash = 1.0 / 16777216.0;
static const uint kWaterFoamOctaves = 3;
static const float kWaterFoamDrift = 0.35;       // Cells drift this many cell sizes per second.
static const float kWaterFoamEdgeStart = 0.45;   // Cell-edge distance where foam starts,
static const float kWaterFoamEdgeEnd = 0.75;     // and where it is solid.
static const float kWaterFoamSolidStart = 0.55;  // Coverage beyond which foam is solid anyway,
static const float kWaterFoamSolidEnd = 0.65;
static const float kWaterFootprintFadeStart = 0.25;// Octaves fade as their cells shrink below a pixel.
static const float kWaterCausticSharpness = 6.0;
static const float kWaterCausticGain = 3.0;
static const float kWaterCausticSpeed = 0.6;     // Cell animation, radians per second.
static const float2 kWaterCausticChroma = float2( 0.012, 0.024 );// Green and blue offsets, in cells.

uint3 WaterHash3( uint3 v ) {
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;

    return v;
}

float2 WaterHash2( int2 cell, uint seed ) {
    return float2( WaterHash3( uint3( int3( cell, 0 ) ) + uint3( 0, 0, seed ) ).xy >> 8u ) * kWaterUnitFromHash;
}

// Cellular ( Worley ) distances: d1 and d2 to the nearest and second-nearest feature point,
// with each point circling its cell by angle t + 2 pi h so the pattern moves without sliding.
float2 WaterCells( float2 p, float time, uint seed ) {
    int2 cell = int2( floor( p ) );
    float2 f = p - float2( cell );
    float2 nearest = float2( 8, 8 );

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            int2 offset = int2( x, y );
            float2 h = WaterHash2( cell + offset, seed );
            float2 point = float2( offset ) + 0.5 + 0.5 * sin( time + 6.2831853 * h );
            float distance = length( point - f );

            nearest = distance < nearest.x ? float2( distance, nearest.x ) : float2( nearest.x, min( nearest.y, distance ) );
        }
    }

    return nearest;
}

// Foam: c the coverage in [0, 1], F the pixel footprint in cells. Each octave k adds cell edges
// e_k = smoothstep( a, b, d2 - d1 ) of a drifting cellular pattern at twice the frequency,
// faded where its cells fall under a pixel; the edges carve the coverage into patches:
//
//   foam = saturate( 2 ( smoothstep( s0, s1, c + 0.1 ) + c avg_k( e_k ) ) )
float WaterFoam( float coverage, float2 position, float time, float footprint ) {
    float edges = 0;
    float weight = 0;

    for ( uint octave = 0; octave < kWaterFoamOctaves; ++octave ) {
        float frequency = exp2( float( octave ) );
        float visible = 1 - smoothstep( kWaterFootprintFadeStart, 1.0, footprint * frequency );
        float2 drift = float2( time, -time ) * kWaterFoamDrift / frequency;
        float2 cells = WaterCells( position * frequency + drift, time, octave );

        edges += smoothstep( kWaterFoamEdgeStart, kWaterFoamEdgeEnd, cells.y - cells.x ) * visible;
        weight += visible;
    }

    float solid = smoothstep( kWaterFoamSolidStart, kWaterFoamSolidEnd, saturate( coverage + 0.1 ) );

    return saturate( 2 * ( solid + coverage * edges / max( weight, 1e-3 ) ) );
}

// Caustics: light focused by the waves gathers along the edges of the cells the surface
// normals would project. The bright web is the inverse of the edge distance,
//
//   I = g ( 1 - saturate( d2 - d1 ) )^s
//
// evaluated per colour channel with small offsets for the dispersion of real caustics.
float WaterCausticChannel( float2 p, float time ) {
    float2 cells = WaterCells( p, time * kWaterCausticSpeed, 7 );

    return kWaterCausticGain * pow( 1 - saturate( cells.y - cells.x ), kWaterCausticSharpness );
}

float3 WaterCaustics( float2 p, float time ) {
    return float3( WaterCausticChannel( p, time ),
        WaterCausticChannel( p + float2( kWaterCausticChroma.x, 0 ), time ),
        WaterCausticChannel( p + float2( 0, kWaterCausticChroma.y ), time ) );
}
