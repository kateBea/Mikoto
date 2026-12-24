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

// Covers the terrain patches this view draws with grass tiles, for one grass description.
//
// The patches come from the terrain's own quadtree walk ( TerrainLodSelect_Comp ), so grass follows
// what is on screen without a tree of its own. Every patch owns the roots whose cell lies on it;
// its cells are cut into tiles of kGrassTileSide x kGrassTileSide candidates, and a tile further
// away takes a larger stride through them. Tiles outside the view or the grass distance are dropped.

#include "base/Grass_Shared.slang"
#include "base/TerrainLod_Helpers.slang"

struct Parameters {
    Pointer mDescriptions;
    Pointer mRecords;
    Pointer mBounds;
    Pointer mGrids;
    Pointer mPatches;
    Pointer mLodCounters;
    Pointer mCamera;
    uint mDescription;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// Blades vary in height and lean, so a tile's box is this many blade heights tall.
static const float kGrassTileHeights = 2.0;

[shader( "compute" )]
[numthreads( kTerrainLodGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    GrassDescription source = LoadBufferValue<GrassDescription>( parameters.mDescriptions, parameters.mDescription * sizeof( GrassDescription ) );
    uint terrain = source.mGrid.z;
    TerrainLodRecord record = LoadBufferValue<TerrainLodRecord>( parameters.mRecords, terrain * sizeof( TerrainLodRecord ) );
    uint patchCount = LoadBufferValue<uint>( parameters.mLodCounters, ( kTerrainMaxLevels + 1 + terrain ) * sizeof( uint ) );

    if ( thread.x >= min( patchCount, record.mPatchCapacity ) ) {
        return;
    }

    uint2 patch = LoadBufferValue<uint2>( parameters.mPatches, ( record.mPatchOffset + thread.x ) * sizeof( uint2 ) );
    uint2 node = uint2( patch.x & 0xffffu, patch.x >> 16 );
    uint level = patch.y & 0xffu;

    TerrainGrid grid = LoadTerrainGrid( parameters.mGrids, record.mGrid );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float2 heights = LoadTerrainNodeBounds( parameters.mBounds, record, level, node );
    heights.y += source.mShape.x * kGrassTileHeights;

    // Neighbouring patches round the same corner the same way, so each root has one owner.
    float spacing = source.mTiling.x;
    int2 firstCell = int2( ceil( GetTerrainPlace( grid, GetTerrainNodePoint( grid, level, node ) ) / spacing ) );
    int2 endCell = int2( ceil( GetTerrainPlace( grid, GetTerrainNodePoint( grid, level, node + 1u ) ) / spacing ) );

    // Jitter and clumps move a blade this far from its cell.
    float displacement = spacing + abs( source.mLimits.z );
    float densityDistance = source.mDetail.y;
    float share = ( source.mPalette.y - source.mPalette.x ) / source.mPalette.z;

    float3 lower;
    float3 upper;
    GetTerrainBox( grid.mWorld, float2( firstCell ) * spacing - displacement, float2( endCell ) * spacing + displacement, heights, lower, upper );

    float3 eye = camera.mViewPosition.xyz;
    uint patchStride = GrassTileStride( length( clamp( eye, lower, upper ) - eye ), densityDistance );
    int2 start = GrassAlignCell( firstCell, patchStride );
    int extent = int( kGrassTileSide * patchStride );
    uint capacity = uint( source.mTiling.y );

    for ( int y = start.y; y < endCell.y; y += extent ) {
        for ( int x = start.x; x < endCell.x; x += extent ) {
            GrassTile tile;
            tile.mFirst = int2( x, y );
            tile.mEnd = min( tile.mFirst + extent, endCell );
            tile.mUnused = 0;

            GetTerrainBox( grid.mWorld, float2( tile.mFirst ) * spacing - displacement, float2( tile.mEnd ) * spacing + displacement, heights, lower, upper );
            float nearest = length( clamp( eye, lower, upper ) - eye );

            if ( nearest >= source.mView.x || !TerrainBoxVisible( lower, upper, camera ) ) {
                continue;
            }

            tile.mStride = max( GrassTileStride( nearest, densityDistance ), patchStride );

            uint slot = InterlockedAddBufferUint( source.mCounter, 0, 1u );

            if ( slot >= capacity ) {
                return;
            }

            StoreBufferValue<GrassTile>( source.mTiles, slot * sizeof( GrassTile ), tile );

            // The roots the density test keeps at most: with the stride s, density distance d and
            // nearest point r, each of the n / s^2 candidates stays with chance s^2 ( d / r )^2.
            float2 candidates = ceil( float2( max( tile.mEnd - GrassAlignCell( tile.mFirst, tile.mStride ), 0 ) ) / float( tile.mStride ) );
            float ratio = densityDistance / max( nearest, densityDistance ) * float( tile.mStride );
            InterlockedAddBufferUint( source.mCounter, sizeof( uint ), uint( ceil( candidates.x * candidates.y * min( ratio * ratio, 1 ) * share ) ) );
        }
    }
}
