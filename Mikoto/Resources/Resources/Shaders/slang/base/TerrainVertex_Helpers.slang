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
// Geomorphing ( Strugar 2009, "Continuous Distance-Dependent Level of Detail for Rendering
// Heightmaps", section 2.3 ), driven by Far Cry 5's screen-size metric ( TerrainShouldSplit ).
// A patch of level L is drawn while its node projects to at most the target size; its parent
// is drawn once the parent projects under the target, i.e. once this level's vertices project
// under half of it. With t = target / pixels_L( vertex ), every odd grid point blends toward the
// coarser surface over t in [ kTerrainMorphStart, 2 ]:
//
//   h' = lerp( h, ( h_a + h_b ) / 2, saturate( ( t - kTerrainMorphStart ) / ( 2 - kTerrainMorphStart ) ) ),
//
// with a and b the two even neighbours on the coarse triangle edge through the point. At the
// switch every vertex has fully morphed, so the parent replaces the patch without a pop. Grid
// positions are regular, so only heights move.
static const float kTerrainMorphStart = 1.5;

struct TerrainPatchPoint {
    uint2 mGrid;  // Finest-grid coordinates of the vertex.
    uint2 mLocal; // Coordinates inside the patch, 0 to kTerrainPatchQuads.
    uint2 mNode;
    uint mLevel;
    uint mEdges;
};

TerrainPatchPoint GetTerrainPatchPoint( uint vertexID, uint instanceID ) {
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

    TerrainPatchPoint point;
    point.mGrid = min( grid, uint2( parameters.mColumns, parameters.mRows ) - 1u );
    point.mLocal = local;
    point.mNode = node;
    point.mLevel = level;
    point.mEdges = edges;
    return point;
}

uint2 TerrainPatchGridPoint( uint vertexID, uint instanceID ) {
    return GetTerrainPatchPoint( vertexID, instanceID ).mGrid;
}

float4 LoadTerrainVertex( uint2 grid ) {
    grid = min( grid, uint2( parameters.mColumns, parameters.mRows ) - 1u );
    return LoadBufferValue<float4>( parameters.mVertices, ( parameters.mFirstVertex + grid.y * parameters.mColumns + grid.x ) * sizeof( float4 ) );
}

// The patch's grid vertex, its height morphed toward the next coarser level ( see above ).
float4 LoadMorphedTerrainVertex( TerrainPatchPoint point, CameraInfo camera ) {
    float4 vertex = LoadTerrainVertex( point.mGrid );
    uint2 odd = point.mLocal & 1u;

    if ( all( odd == 0 ) || ( point.mEdges & kTerrainPatchTopLevel ) != 0 ) {
        return vertex;
    }

    // The coarse triangles split their quads along ( 1, 0 )-( 0, 1 ) ( kTerrainQuadCorners ).
    int step = int( 1u << point.mLevel );
    int2 grid = int2( point.mGrid );
    int2 offset = odd.x != 0 && odd.y != 0 ? int2( step, -step ) : odd.x != 0 ? int2( step, 0 ) : int2( 0, step );
    float4 a = LoadTerrainVertex( uint2( max( grid - offset, 0 ) ) );
    float4 b = LoadTerrainVertex( uint2( max( grid + offset, 0 ) ) );

    // Projected size of this level's node at the vertex, as TerrainShouldSplit measures nodes.
    uint span = kTerrainPatchQuads << point.mLevel;
    float3 first = mul( parameters.mWorld, float4( LoadTerrainVertex( point.mNode * span ).xyz, 1 ) ).xyz;
    float3 last = mul( parameters.mWorld, float4( LoadTerrainVertex( ( point.mNode + 1u ) * span ).xyz, 1 ) ).xyz;
    float size = max( abs( last.x - first.x ), abs( last.z - first.z ) );
    float3 world = mul( parameters.mWorld, float4( vertex.xyz, 1 ) ).xyz;
    float distance = max( length( world - camera.mViewPosition.xyz ), kTerrainMinLodDistance );
    float pixels = size * 0.5 * camera.mScreenDimensions.y * camera.mProjection[1][1] / distance;

    float ratio = kTerrainTargetPatchPixels / max( pixels, 1e-5 );
    float morph = saturate( ( ratio - kTerrainMorphStart ) / ( 2 - kTerrainMorphStart ) );

    vertex.y = lerp( vertex.y, 0.5 * ( a.y + b.y ), morph );
    vertex.w = lerp( vertex.w, 0.5 * ( a.w + b.w ), morph );
    return vertex;
}

// The normal comes from central differences of the neighbouring grid points ( one-sided at the
// edges ), transformed to world space: n = normalize( ( p_front - p_back ) x ( p_right - p_left ) ).
TerrainVaryings GetTerrainVertex( uint vertexID, uint instanceID ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    TerrainPatchPoint point = GetTerrainPatchPoint( vertexID, instanceID );
    uint2 grid = point.mGrid;
    uint2 last = uint2( parameters.mColumns, parameters.mRows ) - 1u;

    float4 vertex = LoadMorphedTerrainVertex( point, camera );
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
    float3 point = LoadMorphedTerrainVertex( GetTerrainPatchPoint( vertexID, instanceID ), camera ).xyz;

    return CameraClipPosition( mul( parameters.mWorld, float4( point, 1 ) ), camera );
}
