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

// GPU quadtree LOD for terrain, after Moore, "Terrain Rendering in Far Cry 5" (GDC 2018).
//
// Each landscape's heightfield grid is cut into patches of kTerrainPatchQuads x kTerrainPatchQuads
// quads, at level kTerrainDetailLevels = S. The S levels below split those further, near the camera,
// where the layers' height maps raise the ground ( TerrainVertex_Helpers ). A node at level L covers
// 2^L x 2^L of the finest patches; from level S up it keeps the local minimum and maximum height
// below it. Every view walks the tree from the roots, culls nodes
// against the frustum, and stops where a node's projected size falls under the pixel target.
// Selection depends only on the node and the camera, so the level a neighbour ends at can be
// recomputed by descending to it; patches use that to stitch edges against coarser neighbours.
//
// CPU mirror: TerrainLodRecord and the constants in TerrainModule.cc.

#pragma once

#include "Camera_Helpers.slang"
#include "TerrainGrid_Helpers.slang"

static const uint kTerrainPatchQuads = 16;
static const uint kTerrainPatchVertices = kTerrainPatchQuads * kTerrainPatchQuads * 6;
static const uint kTerrainMaxLevels = 12;
static const uint kTerrainDetailLevels = 3;
static const uint kTerrainLodGroupSize = 64;

// Nodes closer than this are treated as this close, so the error metric stays finite.
static const float kTerrainMinLodDistance = 0.5;

// Projected patch size the walk aims for; keep in sync with TerrainModule.cc.
static const float kTerrainTargetPatchPixels = 128.0;

// Edge bits of a patch whose neighbour is one level coarser.
static const uint kTerrainEdgeLeft = 1u << 0;  // -x
static const uint kTerrainEdgeRight = 1u << 1; // +x
static const uint kTerrainEdgeBack = 1u << 2;  // -z
static const uint kTerrainEdgeFront = 1u << 3; // +z
// Set on patches of a landscape's top level: nothing coarser follows, so they never morph.
static const uint kTerrainPatchTopLevel = 1u << 4;

// In a node's level: the camera doesn't see it, but it may cast a shadow into the picture.
static const uint kTerrainHiddenNode = 1u << 31;

struct TerrainLodRecord {
    uint mGrid;         // The landscape's number in the terrain grids.
    uint mLevels;
    uint2 mLeaves;      // Finest patches along x and z.
    uint mPatchOffset;  // First patch slot of this landscape.
    uint mPatchCapacity;
    uint mBoundsOffsets[kTerrainMaxLevels]; // First node of each level, in float2 records.
    float mReach;       // Metres its grass reaches past the ground: a node is seen as this much larger.
    float mRelief;      // Metres its layers raise the ground at most.
    float mDetailRange; // How near the camera the finer levels start; 0 without relief.
    uint mUnused;
};

// Patch record: x = node x | node z << 16, y = level | edge mask << 8.
uint2 PackTerrainPatch( uint2 node, uint level, uint edges ) {
    return uint2( node.x | ( node.y << 16 ), level | ( edges << 8 ) );
}

uint2 TerrainNodesAt( TerrainLodRecord record, uint level ) {
    return ( record.mLeaves + ( 1u << level ) - 1u ) >> level;
}

// Where a node starts, in grid points: whole ones from level kTerrainDetailLevels up.
float2 GetTerrainNodePoint( TerrainGrid grid, uint level, uint2 node ) {
    float2 point = float2( node * ( kTerrainPatchQuads << level ) ) / float( 1u << kTerrainDetailLevels );
    return min( point, float2( GetTerrainLastPoint( grid ) ) );
}

// Finer nodes share the bounds of the patch they split.
float2 LoadTerrainNodeBounds( Pointer bounds, TerrainLodRecord record, uint level, uint2 node ) {
    if ( level < kTerrainDetailLevels ) {
        node >>= kTerrainDetailLevels - level;
        level = kTerrainDetailLevels;
    }

    uint index = record.mBoundsOffsets[level] + node.y * TerrainNodesAt( record, level ).x + node.x;

    return LoadBufferValue<float2>( bounds, index * sizeof( float2 ) );
}

// World-space box of a rectangle of terrain between two heights, all in its own space.
void GetTerrainBox( float4x4 toWorld, float2 first, float2 last, float2 heights, out float3 lower, out float3 upper ) {
    lower = 1e30;
    upper = -1e30;

    for ( uint corner = 0; corner < 8; ++corner ) {
        float3 local = float3( ( corner & 1 ) != 0 ? last.x : first.x, ( corner & 2 ) != 0 ? heights.y : heights.x, ( corner & 4 ) != 0 ? last.y : first.y );
        float3 world = mul( toWorld, float4( local, 1 ) ).xyz;
        lower = min( lower, world );
        upper = max( upper, world );
    }
}

// World-space box of a node: the grid corners it spans at its height range, transformed.
void TerrainNodeBox( TerrainGrid grid, Pointer bounds, TerrainLodRecord record, uint level, uint2 node, out float3 lower, out float3 upper ) {
    float2 first = GetTerrainPlace( grid, GetTerrainNodePoint( grid, level, node ) );
    float2 last = GetTerrainPlace( grid, GetTerrainNodePoint( grid, level, node + 1u ) );
    float2 heights = LoadTerrainNodeBounds( bounds, record, level, node ) + float2( 0, record.mRelief );

    GetTerrainBox( grid.mWorld, first, last, heights, lower, upper );
}

// Projected size: a node of world extent s at distance d covers
//
//   pixels = s ( h / 2 ) P[1][1] / max( d, d_min )
//
// screen pixels, with h the viewport height and P the projection. It splits while that exceeds
// the target, so on screen every patch spans about the same number of pixels.
//
// From the grid's own resolution down it splits by distance alone, each level from half as far as
// the one above: d < R 2^( L - S ), with R the detail range. R is twice a patch, so neighbours never
// differ by more than one level.
bool TerrainShouldSplit( TerrainGrid grid, Pointer bounds, TerrainLodRecord record, uint level, uint2 node, CameraInfo camera, float targetPixels ) {
    if ( level == 0 ) {
        return false;
    }

    float3 lower;
    float3 upper;
    TerrainNodeBox( grid, bounds, record, level, node, lower, upper );

    float3 eye = camera.mViewPosition.xyz;
    float distance = length( clamp( eye, lower, upper ) - eye );

    if ( level <= kTerrainDetailLevels ) {
        return distance < record.mDetailRange * exp2( float( level ) - float( kTerrainDetailLevels ) );
    }

    float size = max( upper.x - lower.x, upper.z - lower.z );
    float scale = 0.5 * camera.mScreenDimensions.y * camera.mProjection[1][1];

    return size * scale / max( distance, kTerrainMinLodDistance ) > targetPixels;
}

// Level the tree ends at for the leaf containing a point, found by repeating the split test
// from the root. Matches what selection emits there, since neither depends on culling.
uint TerrainLevelAt( TerrainGrid grid, Pointer bounds, TerrainLodRecord record, uint2 leaf, CameraInfo camera, float targetPixels ) {
    uint level = record.mLevels - 1;

    while ( TerrainShouldSplit( grid, bounds, record, level, leaf >> level, camera, targetPixels ) ) {
        --level;
    }

    return level;
}

// A box is outside when it lies fully behind one of the four side planes of P V. Each plane is
// a sum or difference of rows of the matrix ( Gribb and Hartmann ); near and far are not tested.
bool TerrainBoxVisible( float3 lower, float3 upper, CameraInfo camera ) {
    float4x4 clip = mul( camera.mProjection, camera.mViewMatrix );
    float4 planes[4] = { clip[3] + clip[0], clip[3] - clip[0], clip[3] + clip[1], clip[3] - clip[1] };

    for ( uint index = 0; index < 4; ++index ) {
        float3 farthest = select( planes[index].xyz >= 0, upper, lower );

        if ( dot( planes[index].xyz, farthest ) + planes[index].w < 0 ) {
            return false;
        }
    }

    return true;
}
