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

// Writes one ray-traced surface ( RayTracingModule::WriteSurfaces ) into its region of the
// deformed buffer. A surface is a regular grid of C x R vertices; its region holds four float4
// blocks of C R rows each ( kRaySurfaceBlocks ):
//
//   [ position ][ normal ][ previous position ][ colour ]
//
// Terrain copies the grid point p( c, r ) ( local xyz, w = normalised height )
// and takes the normal from central differences, clamped at the borders:
//
//   n = normalize( ( p( c, r + 1 ) - p( c, r - 1 ) ) x ( p( c + 1, r ) - p( c - 1, r ) ) )
//
// which faces +y for an unsheared grid ( x along columns, z along rows ), matching the winding
// of the packed grid indices. The position's w keeps the normalised height, which terrain hits
// read for the layer rules ( TerrainMaterial_Helpers ); the BLAS reads only xyz. Terrain hits
// shade from the terrain's own layers, so the colour block stays neutral.

#include "base/TerrainGrid_Helpers.slang"

static const uint kSurfaceGroupSize = 256;
static const uint kResetHistoryBit = 1u << 0;

static const float4 kNeutralColor = float4( 1.0 );

struct SurfaceParameters {
    uint64_t mGrids;   // the terrain grids
    uint64_t mDeformed;
    uint mRegion;      // first float4 of the region
    uint mTerrain;     // this surface's number in them
    uint mColumns;
    uint mRows;
    uint mFlags;       // kResetHistoryBit: the region is new, previous = current
    uint mPadding;
};
MKT_DECLARE_PUSH_CONSTANT( SurfaceParameters, parameters );

[shader( "compute" )]
[numthreads( kSurfaceGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint vertexCount = parameters.mColumns * parameters.mRows;
    uint vertex = thread.x;

    if ( vertex >= vertexCount ) {
        return;
    }

    TerrainGrid grid = LoadTerrainGrid( parameters.mGrids, parameters.mTerrain );
    int2 place = int2( vertex % parameters.mColumns, vertex / parameters.mColumns );
    float4 point = LoadTerrainPoint( grid, place );
    float3 alongRows = LoadTerrainPoint( grid, place + int2( 0, 1 ) ).xyz - LoadTerrainPoint( grid, place - int2( 0, 1 ) ).xyz;
    float3 alongColumns = LoadTerrainPoint( grid, place + int2( 1, 0 ) ).xyz - LoadTerrainPoint( grid, place - int2( 1, 0 ) ).xyz;
    float3 normal = cross( alongRows, alongColumns );
    normal = dot( normal, normal ) > 0.0 ? normalize( normal ) : float3( 0.0, 1.0, 0.0 );

    RWBufferReference<float4> rows = ( RWBufferReference<float4> )parameters.mDeformed;
    uint current = parameters.mRegion + vertex;
    uint previous = parameters.mRegion + 2 * vertexCount + vertex;

    // The previous rows take the shape this write replaces ( or this one, for a new region ).
    rows[previous] = ( parameters.mFlags & kResetHistoryBit ) != 0 ? point : rows[current];
    rows[current] = point;
    rows[parameters.mRegion + vertexCount + vertex] = float4( normal, 0.0 );
    rows[parameters.mRegion + 3 * vertexCount + vertex] = kNeutralColor;
}
