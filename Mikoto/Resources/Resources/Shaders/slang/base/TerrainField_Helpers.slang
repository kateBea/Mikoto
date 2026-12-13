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

// Height-field sampling: a landscape's surface at any UV, from its grid of TerrainGeometry_Comp
// vertices ( one float4 per grid point: local position and normalised height ). Positions and
// heights are bilinear between the four surrounding grid points; the tangents are the central
// differences the vertex shader uses ( TerrainVertex_Helpers ), blended the same way, so baked
// and rasterised terrain agree.

#pragma once

#include "Memory_Helpers.slang"
#include "BufferReference.slang"

struct TerrainField {
    float4x4 mWorld;
    Pointer mVertices;
    uint mFirstVertex;
    uint mColumns;
    uint mRows;
};

struct TerrainFieldSample {
    float3 mWorld;
    float3 mNormal;
    float mHeight;   // Normalised height, as the vertex's w.
    float3 mWorldDu; // d( world ) / d( uv.x ) and d( world ) / d( uv.y ).
    float3 mWorldDv;
};

float4 LoadTerrainFieldVertex( TerrainField field, int2 grid ) {
    uint2 clamped = uint2( clamp( grid, 0, int2( field.mColumns, field.mRows ) - 1 ) );
    return LoadBufferValue<float4>( field.mVertices, ( field.mFirstVertex + clamped.y * field.mColumns + clamped.x ) * sizeof( float4 ) );
}

// Local-space differences across a grid point: ( right - left, front - back ), one-sided at edges.
void GetTerrainFieldTangents( TerrainField field, int2 grid, out float3 tangent, out float3 bitangent ) {
    tangent = LoadTerrainFieldVertex( field, grid + int2( 1, 0 ) ).xyz - LoadTerrainFieldVertex( field, grid - int2( 1, 0 ) ).xyz;
    bitangent = LoadTerrainFieldVertex( field, grid + int2( 0, 1 ) ).xyz - LoadTerrainFieldVertex( field, grid - int2( 0, 1 ) ).xyz;
}

TerrainFieldSample SampleTerrainField( TerrainField field, float2 uv ) {
    float2 cells = float2( field.mColumns - 1, field.mRows - 1 );
    float2 point = saturate( uv ) * cells;
    int2 low = min( int2( floor( point ) ), int2( cells ) - 1 );
    float2 blend = point - float2( low );

    static const int2 kCorners[4] = { int2( 0, 0 ), int2( 1, 0 ), int2( 0, 1 ), int2( 1, 1 ) };
    float weights[4] = { ( 1 - blend.x ) * ( 1 - blend.y ), blend.x * ( 1 - blend.y ), ( 1 - blend.x ) * blend.y, blend.x * blend.y };

    float4 vertex = 0;
    float3 tangent = 0;
    float3 bitangent = 0;
    float4 corners[4];

    for ( uint index = 0; index < 4; ++index ) {
        int2 grid = low + kCorners[index];
        float3 cornerTangent;
        float3 cornerBitangent;
        corners[index] = LoadTerrainFieldVertex( field, grid );
        GetTerrainFieldTangents( field, grid, cornerTangent, cornerBitangent );

        vertex += corners[index] * weights[index];
        tangent += cornerTangent * weights[index];
        bitangent += cornerBitangent * weights[index];
    }

    float3 worldTangent = mul( field.mWorld, float4( tangent, 0 ) ).xyz;
    float3 worldBitangent = mul( field.mWorld, float4( bitangent, 0 ) ).xyz;

    // One cell spans 1 / cells of UV.
    float3 cellU = lerp( corners[1].xyz - corners[0].xyz, corners[3].xyz - corners[2].xyz, blend.y );
    float3 cellV = lerp( corners[2].xyz - corners[0].xyz, corners[3].xyz - corners[1].xyz, blend.x );

    TerrainFieldSample sample;
    sample.mWorld = mul( field.mWorld, float4( vertex.xyz, 1 ) ).xyz;
    sample.mNormal = normalize( cross( worldBitangent, worldTangent ) );
    sample.mHeight = vertex.w;
    sample.mWorldDu = mul( field.mWorld, float4( cellU * cells.x, 0 ) ).xyz;
    sample.mWorldDv = mul( field.mWorld, float4( cellV * cells.y, 0 ) ).xyz;
    return sample;
}
