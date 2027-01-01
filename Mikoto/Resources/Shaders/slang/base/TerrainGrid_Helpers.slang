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

// A terrain's ground: one height per point of a regular grid, 16 bits or a float, with the
// numbers that turn it into metres. Every reader of terrain goes through these functions.
//
// CPU mirror: TerrainGrid in Graphics/Modules/Landscape/TerrainMaps.hh.

#pragma once

#include "Memory_Helpers.slang"

static const uint kTerrainFloatHeights = 1;
static const float kTerrainLargestShort = 65535.0;

struct TerrainGrid {
    float4x4 mWorld;
    float4x4 mWorldToLocal;
    float2 mOrigin;       // Local x and z of the first point, in metres.
    float mSpacing;       // Metres between points.
    float mBaseElevation;
    float mHeightScale;   // Metres of one unit of height.
    float mRangeMinimum;  // The height a 16-bit zero stands for, in units.
    float mRangeSize;     // From there to the largest 16-bit value.
    uint mFormat;         // kTerrainFloatHeights, or 0 for 16 bits.
    uint mColumns;
    uint mRows;
    uint2 mReserved;
    Pointer mHeights;
    Pointer mHoles;       // One bit per quad, set where the ground is open; 0 without holes.
};

// The grids of a view's terrains follow their count.
static const uint kTerrainGridsOffset = 16;

uint GetTerrainGridCount( Pointer grids ) {
    return grids == 0 ? 0 : LoadBufferValue<uint>( grids, 0 );
}

TerrainGrid LoadTerrainGrid( Pointer grids, uint index ) {
    return LoadBufferValue<TerrainGrid>( grids, kTerrainGridsOffset + index * sizeof( TerrainGrid ) );
}

int2 GetTerrainLastPoint( TerrainGrid grid ) {
    return int2( grid.mColumns, grid.mRows ) - 1;
}

// A point's height in units of the height scale. Points outside take the edge's.
float LoadTerrainUnits( TerrainGrid grid, int2 point ) {
    uint2 clamped = uint2( clamp( point, 0, GetTerrainLastPoint( grid ) ) );
    uint index = clamped.y * grid.mColumns + clamped.x;

    if ( grid.mFormat == kTerrainFloatHeights ) {
        return LoadBufferValue<float>( grid.mHeights, index * sizeof( float ) );
    }

    uint pair = LoadBufferValue<uint>( grid.mHeights, ( index / 2 ) * sizeof( uint ) );
    uint value = ( index & 1u ) != 0 ? pair >> 16 : pair & 0xffffu;
    return grid.mRangeMinimum + float( value ) * grid.mRangeSize / kTerrainLargestShort;
}

float GetTerrainElevation( TerrainGrid grid, float units ) {
    return grid.mBaseElevation + units * grid.mHeightScale;
}

float2 GetTerrainPlace( TerrainGrid grid, float2 point ) {
    return grid.mOrigin + point * grid.mSpacing;
}

// A grid point: its local position, and in w its height in units.
float4 LoadTerrainPoint( TerrainGrid grid, int2 point ) {
    int2 clamped = clamp( point, 0, GetTerrainLastPoint( grid ) );
    float units = LoadTerrainUnits( grid, clamped );
    float2 place = GetTerrainPlace( grid, float2( clamped ) );
    return float4( place.x, GetTerrainElevation( grid, units ), place.y, units );
}

bool IsTerrainHole( TerrainGrid grid, int2 quad ) {
    if ( grid.mHoles == 0 || any( quad < 0 ) || any( quad >= GetTerrainLastPoint( grid ) ) ) {
        return false;
    }

    uint index = uint( quad.y ) * ( grid.mColumns - 1 ) + uint( quad.x );
    return ( LoadBufferValue<uint>( grid.mHoles, ( index / 32 ) * sizeof( uint ) ) >> ( index % 32 ) & 1u ) != 0;
}

// Whether the ground is open at a landscape UV.
bool IsTerrainOpen( TerrainGrid grid, float2 uv ) {
    return grid.mHoles != 0 && IsTerrainHole( grid, int2( floor( uv * float2( GetTerrainLastPoint( grid ) ) ) ) );
}

// The ground on the mesh's own triangles, at a position in grid points: quads split along
// ( 1, 0 )-( 0, 1 ). tangent and bitangent run along that triangle's x and z edges.
float4 SampleTerrainTriangle( TerrainGrid grid, float2 position, out float3 tangent, out float3 bitangent ) {
    int2 low = clamp( int2( floor( position ) ), 0, GetTerrainLastPoint( grid ) - 1 );
    float2 f = position - float2( low );
    float4 a = LoadTerrainPoint( grid, low );
    float4 b = LoadTerrainPoint( grid, low + int2( 1, 0 ) );
    float4 c = LoadTerrainPoint( grid, low + int2( 0, 1 ) );
    float4 d = LoadTerrainPoint( grid, low + int2( 1, 1 ) );
    bool first = f.x + f.y <= 1;
    tangent = ( first ? b - a : d - c ).xyz;
    bitangent = ( first ? c - a : d - b ).xyz;
    return first ? a + ( b - a ) * f.x + ( c - a ) * f.y : d + ( c - d ) * ( 1 - f.x ) + ( b - d ) * ( 1 - f.y );
}
