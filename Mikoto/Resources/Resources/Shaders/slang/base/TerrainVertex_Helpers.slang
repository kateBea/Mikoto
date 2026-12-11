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

// Vertex pulling for terrain patches: each instance is one patch the LOD walk selected, each
// vertex one corner of its fixed 16 x 16 quad grid, placed on the landscape's heightfield grid.

#pragma once

#include "Camera_Helpers.slang"
#include "TerrainLod_Helpers.slang"
#include "TerrainRender_Helpers.slang"
#include "TerrainSurface_Helpers.slang"

struct TerrainVaryings {
    // Match the fragment registers before appending the rasterizer position.
    // https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-signatures
    float mHeight : TEXCOORD0;
    float2 mGrid : TEXCOORD1;
    float3 mWorld : TEXCOORD2;
    float3 mNormal : TEXCOORD3;
    float2 mUv : TEXCOORD4;
    float4 mPosition : SV_Position;
};

// Corner offsets of the two triangles of a quad, in the original grid's winding:
// ( a, c, a + 1 ) and ( a + 1, c, c + 1 ), with c the vertex one row further.
static const uint2 kTerrainQuadCorners[6] = { uint2( 0, 0 ), uint2( 0, 1 ), uint2( 1, 0 ), uint2( 1, 0 ), uint2( 0, 1 ), uint2( 1, 1 ) };

// Grid coordinates of a patch vertex. A patch at level L steps 2^L grid points per vertex.
// Along an edge whose neighbour is one level coarser, odd vertices move onto the even one
// below them, so both sides share the same edge and no cracks open ( FC5 stitching ).
uint2 TerrainPatchGridPoint( uint vertexID, uint instanceID ) {
    uint2 patch = LoadBufferValue<uint2>( parameters.mPatches, instanceID * sizeof( uint2 ) );
    uint2 node = uint2( patch.x & 0xffffu, patch.x >> 16 );
    uint level = patch.y & 0xffu;
    uint edges = patch.y >> 8;

    uint quad = vertexID / 6u;
    uint2 local = uint2( quad % kTerrainPatchQuads, quad / kTerrainPatchQuads ) + kTerrainQuadCorners[vertexID % 6u];

    if ( ( local.x == 0 && ( edges & kTerrainEdgeLeft ) != 0 ) || ( local.x == kTerrainPatchQuads && ( edges & kTerrainEdgeRight ) != 0 ) ) {
        local.y &= ~1u;
    }

    if ( ( local.y == 0 && ( edges & kTerrainEdgeBack ) != 0 ) || ( local.y == kTerrainPatchQuads && ( edges & kTerrainEdgeFront ) != 0 ) ) {
        local.x &= ~1u;
    }

    uint2 grid = ( node * kTerrainPatchQuads + local ) << level;

    return min( grid, uint2( parameters.mColumns, parameters.mRows ) - 1u );
}

float4 LoadTerrainVertex( uint2 grid ) {
    return LoadBufferValue<float4>( parameters.mVertices, ( parameters.mFirstVertex + grid.y * parameters.mColumns + grid.x ) * sizeof( float4 ) );
}

// The normal comes from central differences of the neighbouring grid points ( one-sided at the
// edges ), transformed to world space: n = normalize( ( p_front - p_back ) x ( p_right - p_left ) ).
TerrainVaryings GetTerrainVertex( uint vertexID, uint instanceID ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    uint2 grid = TerrainPatchGridPoint( vertexID, instanceID );
    uint2 last = uint2( parameters.mColumns, parameters.mRows ) - 1u;

    float4 vertex = LoadTerrainVertex( grid );
    float4 worldPosition = mul( parameters.mWorld, float4( vertex.xyz, 1.0f ) );

    float3 left = LoadTerrainVertex( uint2( grid.x > 0 ? grid.x - 1 : grid.x, grid.y ) ).xyz;
    float3 right = LoadTerrainVertex( uint2( min( grid.x + 1, last.x ), grid.y ) ).xyz;
    float3 back = LoadTerrainVertex( uint2( grid.x, grid.y > 0 ? grid.y - 1 : grid.y ) ).xyz;
    float3 front = LoadTerrainVertex( uint2( grid.x, min( grid.y + 1, last.y ) ) ).xyz;

    float3 tangent = mul( parameters.mWorld, float4( right - left, 0 ) ).xyz;
    float3 bitangent = mul( parameters.mWorld, float4( front - back, 0 ) ).xyz;

    TerrainVaryings output;
    output.mPosition = CameraClipPosition( worldPosition, camera );
    output.mHeight = vertex.w;
    output.mWorld = worldPosition.xyz;
    output.mNormal = normalize( cross( bitangent, tangent ) );
    output.mUv = float2( grid ) / float2( last );

    // Integer coordinates mark actual grid vertices even after height displacement.
    output.mGrid = float2( grid );

    return output;
}

// Position only, for depth passes.
float4 GetTerrainClipPosition( uint vertexID, uint instanceID ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float3 point = LoadTerrainVertex( TerrainPatchGridPoint( vertexID, instanceID ) ).xyz;

    return CameraClipPosition( mul( parameters.mWorld, float4( point, 1 ) ), camera );
}
