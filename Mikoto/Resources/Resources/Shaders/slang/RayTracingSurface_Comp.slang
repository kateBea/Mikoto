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
// Terrain copies TerrainGeometry_Comp's grid point p( c, r ) ( local xyz, w = normalised height )
// and takes the normal from central differences, clamped at the borders:
//
//   n = normalize( ( p( c, r + 1 ) - p( c, r - 1 ) ) x ( p( c + 1, r ) - p( c - 1, r ) ) )
//
// which faces +y for an unsheared grid ( x along columns, z along rows ), matching the winding
// of the packed grid indices. The position's w keeps the normalised height, which terrain hits
// read for the layer rules ( TerrainMaterial_Helpers ); the BLAS reads only xyz. Terrain hits
// shade from the terrain's own layers, so the colour block stays neutral.

#include "base/Memory_Helpers.slang"

static const uint kSurfaceGroupSize = 256;
static const uint kResetHistoryBit = 1u << 0;

static const float4 kNeutralColor = float4( 1.0 );

struct SurfaceParameters {
    uint64_t mSource;  // terrain: TerrainGenerationInfo::mVertices
    uint64_t mDeformed;
    uint mRegion;      // first float4 of the region
    uint mFirstVertex; // first grid point of this surface in mSource
    uint mColumns;
    uint mRows;
    uint mFlags;       // kResetHistoryBit: the region is new, previous = current
    uint mPadding;
};
MKT_DECLARE_PUSH_CONSTANT( SurfaceParameters, parameters );

float4 LoadGridPoint4( uint column, uint row ) {
    BufferReference<float4> points = ( BufferReference<float4> )parameters.mSource;
    return points[parameters.mFirstVertex + row * parameters.mColumns + column];
}

float3 LoadGridPoint( uint column, uint row ) {
    return LoadGridPoint4( column, row ).xyz;
}

[shader( "compute" )]
[numthreads( kSurfaceGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint vertexCount = parameters.mColumns * parameters.mRows;
    uint vertex = thread.x;

    if ( vertex >= vertexCount ) {
        return;
    }

    uint row = vertex / parameters.mColumns;
    uint column = vertex % parameters.mColumns;
    uint lastColumn = parameters.mColumns - 1;
    uint lastRow = parameters.mRows - 1;

    float4 point = LoadGridPoint4( column, row );
    float3 position = point.xyz;
    float3 alongRows = LoadGridPoint( column, min( row + 1, lastRow ) ) - LoadGridPoint( column, row > 0 ? row - 1 : 0 );
    float3 alongColumns = LoadGridPoint( min( column + 1, lastColumn ), row ) - LoadGridPoint( column > 0 ? column - 1 : 0, row );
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
