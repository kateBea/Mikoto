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

// Builds one level of a landscape's height bounds tree: the grid's own patches ( level
// kTerrainDetailLevels ) read their ( 16 + 1 )^2 grid points, higher levels take the minimum and
// maximum of their four children.

#include "base/TerrainLod_Helpers.slang"

struct Parameters {
    Pointer mRecords;
    Pointer mBounds;
    Pointer mGrids;
    uint mTerrain;
    uint mLevel;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( kTerrainLodGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    TerrainLodRecord record = LoadBufferValue<TerrainLodRecord>( parameters.mRecords, parameters.mTerrain * sizeof( TerrainLodRecord ) );
    uint level = parameters.mLevel;
    uint2 nodes = TerrainNodesAt( record, level );

    if ( thread.x >= nodes.x * nodes.y ) {
        return;
    }

    uint2 node = uint2( thread.x % nodes.x, thread.x / nodes.x );
    float2 heights = float2( 1e30, -1e30 );

    if ( level == kTerrainDetailLevels ) {
        TerrainGrid grid = LoadTerrainGrid( parameters.mGrids, record.mGrid );
        uint2 first = node * kTerrainPatchQuads;

        for ( uint z = 0; z <= kTerrainPatchQuads; ++z ) {
            for ( uint x = 0; x <= kTerrainPatchQuads; ++x ) {
                float height = GetTerrainElevation( grid, LoadTerrainUnits( grid, int2( first + uint2( x, z ) ) ) );
                heights = float2( min( heights.x, height ), max( heights.y, height ) );
            }
        }
    }
    else {
        uint2 children = TerrainNodesAt( record, level - 1 );

        for ( uint child = 0; child < 4; ++child ) {
            uint2 below = node * 2u + uint2( child & 1, child >> 1 );

            if ( all( below < children ) ) {
                float2 range = LoadTerrainNodeBounds( parameters.mBounds, record, level - 1, below );
                heights = float2( min( heights.x, range.x ), max( heights.y, range.y ) );
            }
        }
    }

    StoreBufferValue<float2>( parameters.mBounds, ( record.mBoundsOffsets[level] + thread.x ) * sizeof( float2 ), heights );
}
