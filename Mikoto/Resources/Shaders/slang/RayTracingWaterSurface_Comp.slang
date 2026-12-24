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

// Writes one ray-traced water plane ( RayTracingModule::WriteSurfaces, RaySurfaceKind::eWater )
// into its region of the deformed buffer, laid out like every surface ( RayTracingSurface_Comp ):
//
//   [ position ][ normal ][ previous position ][ colour ]
//
// The raster plane ( WaterPlane_Vert ) adapts its grid to the camera; traced water is seen by
// every view and by reflection and refraction rays, so it uses the plane's uniform local grid
// rest( u, v ) = ( u w, 0, v d ) with w x d the plane's bounds, displaced by the same functions:
//
//   p = rest + D( rest ) weight( rest ) + ( 0, interaction( rest ), 0 )
//
// An infinite ocean has no bounds: its grid is centred under the camera and reaches kOceanReach metres,
// with its points a metre apart there and ever further away from it ( rest = c + R sinh( k t ) / sinh( k ) ).
// A river's points are its strip's, in world space ( WaterRiver_Helpers ).
//
// D is the FFT cascades' displacement or the summed waves ( EvaluateWater ). The normal comes
// from central differences of p over the grid, so it matches the triangles the BLAS sees.

#include "base/Water_Helpers.slang"
#include "base/WaterRiver_Helpers.slang"

static const uint kWaterSurfaceGroupSize = 256;
static const uint kResetHistoryBit = 1u << 0;
static const float4 kNeutralColor = float4( 1.0 );
static const float kOceanReach = 8000.0;// Metres; RayTracingScene.cc bounds the ocean by it.
static const float kOceanBend = 6.0;

struct WaterSurfaceParameters {
    uint64_t mSurfaces;    // WaterSimulationModuleInfo::mSurfaces
    uint64_t mWaves;       // WaterSimulationModuleInfo::mWaves
    uint64_t mDisplacement;// WaterSimulationModuleInfo::mFftDisplacement
    uint64_t mDeformed;
    uint mRegion;          // first float4 of the region
    uint mRecord;          // this plane's WaterSurface
    uint mColumns;
    uint mRows;
    uint mFlags;           // kResetHistoryBit: the region is new, previous = current
    uint3 mPadding;
};
MKT_DECLARE_PUSH_CONSTANT( WaterSurfaceParameters, parameters );

float3 DisplacedWaterPoint( WaterSurface surface, uint column, uint row ) {
    if ( ( surface.mGeometry.w & kWaterRiver ) != 0 ) {
        RiverVertex vertex = LoadRiverVertex( surface, row, column );
        float footprint = 2 * abs( vertex.mPosition.w ) / max( float( parameters.mColumns - 1 ), 1 );
        float3 position = vertex.mPosition.xyz;
        position.y += GetRiverDisplacement( surface, position.xz, vertex.mFlow.xy, footprint ).y * smoothstep( 0, kRiverRippleDepth, vertex.mFlow.w );
        return position;
    }

    float2 cells = float2( parameters.mColumns - 1, parameters.mRows - 1 );
    float2 uv = float2( column, row ) / cells;
    float3 rest = float3( uv.x * surface.mBounds.x, 0, uv.y * surface.mBounds.y );

    // The grid spacing is the footprint the FFT filters its cascades to ( as the raster
    // mesh footprint does ), so the traced surface carries no detail its grid cannot hold.
    float2 spacing = surface.mBounds.xy / cells;
    float footprint = max( spacing.x, spacing.y );

    if ( ( surface.mGeometry.w & kWaterUnbounded ) != 0 ) {
        float2 scale = float2( length( mul( ( float3x3 )surface.mWorld, float3( 1, 0, 0 ) ) ), length( mul( ( float3x3 )surface.mWorld, float3( 0, 0, 1 ) ) ) );
        float2 reach = kOceanReach / scale;
        float2 bend = ( uv * 2 - 1 ) * kOceanBend;
        rest.xz = surface.mGeometryLod.xy + reach * sinh( bend ) / sinh( kOceanBend );
        float2 step = reach * cosh( bend ) / sinh( kOceanBend ) * 2 * kOceanBend / cells;
        footprint = max( step.x, step.y );
    }

    float3 position;
    if ( surface.mSimulation.z == kWaterSimulationFft ) {
        position = rest + GetWaterFftDisplacement( surface, parameters.mDisplacement, rest.xz, footprint );
    }
    else {
        float3 tangentX;
        float3 tangentZ;
        EvaluateWater( rest, surface, parameters.mWaves, position, tangentX, tangentZ );
    }

    position = rest + ( position - rest ) * WaterWaveWeight( surface, rest.xz );
    position.y += WaterInteractionHeight( surface, rest.xz );
    return position;
}

[shader( "compute" )]
[numthreads( kWaterSurfaceGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint vertexCount = parameters.mColumns * parameters.mRows;
    uint vertex = thread.x;

    if ( vertex >= vertexCount ) {
        return;
    }

    BufferReference<WaterSurface> surfaces = ( BufferReference<WaterSurface> )parameters.mSurfaces;
    WaterSurface surface = surfaces[parameters.mRecord];

    uint row = vertex / parameters.mColumns;
    uint column = vertex % parameters.mColumns;
    uint lastColumn = parameters.mColumns - 1;
    uint lastRow = parameters.mRows - 1;

    float3 position = DisplacedWaterPoint( surface, column, row );
    float3 alongRows = DisplacedWaterPoint( surface, column, min( row + 1, lastRow ) ) -
                       DisplacedWaterPoint( surface, column, row > 0 ? row - 1 : 0 );
    float3 alongColumns = DisplacedWaterPoint( surface, min( column + 1, lastColumn ), row ) -
                          DisplacedWaterPoint( surface, column > 0 ? column - 1 : 0, row );
    float3 normal = cross( alongRows, alongColumns );
    normal = dot( normal, normal ) > 0.0 ? normalize( normal ) : float3( 0.0, 1.0, 0.0 );

    RWBufferReference<float4> rows = ( RWBufferReference<float4> )parameters.mDeformed;
    uint current = parameters.mRegion + vertex;
    uint previous = parameters.mRegion + 2 * vertexCount + vertex;

    // The previous rows take the surface this write replaces ( or this one, for a new region ).
    // An ocean's points move with the camera, so theirs is where they are.
    bool isStill = ( parameters.mFlags & kResetHistoryBit ) != 0 || ( surface.mGeometry.w & ( kWaterUnbounded | kWaterRiver ) ) == kWaterUnbounded;
    rows[previous] = isStill ? float4( position, 0.0 ) : rows[current];
    rows[current] = float4( position, 0.0 );
    rows[parameters.mRegion + vertexCount + vertex] = float4( normal, 0.0 );
    rows[parameters.mRegion + 3 * vertexCount + vertex] = kNeutralColor;
}
