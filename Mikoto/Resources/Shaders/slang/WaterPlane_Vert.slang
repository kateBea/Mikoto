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

// Place the water surface using its finite or projected-ocean geometry path. Wave displacement
// and world-space attributes are evaluated before projection.

#include "base/Camera_Helpers.slang"
#include "base/Water_Helpers.slang"
#include "base/WaterRiver_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( WaterParameters, parameters );

// A river's points come from its course; ripples and the depth over the bed move them a little.
WaterVaryings GetRiverVaryings( WaterSurface surface, CameraInfo camera, uint vertexID ) {
    RiverVertex vertex = GetRiverCorner( surface, vertexID );
    float footprint = 2 * abs( vertex.mPosition.w ) / max( float( surface.mRiverGrid.y - 1 ), 1 );
    float3 position = vertex.mPosition.xyz;
    position.y += GetRiverDisplacement( surface, position.xz, vertex.mFlow.xy, footprint ).y * smoothstep( 0, kRiverRippleDepth, vertex.mFlow.w );

    WaterVaryings output;
    output.mPosition = CameraClipPosition( float4( position, 1 ), camera );
    output.mWorldPosition = position;
    output.mRestPosition = position.xz;
    output.mMeshFootprint = footprint;
    output.mGrid = float2( vertex.mPosition.w, vertex.mPlace.w );
    output.mFlow = vertex.mFlow;
    output.mPlace = vertex.mPlace;
    output.mJoin = vertex.mJoin.xy;
    return output;
}

[shader( "vertex" )]
WaterVaryings main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID ) {
    BufferReference<WaterSurface> surfaces = ( BufferReference<WaterSurface> )parameters.mSurfaces;
    WaterSurface surface = surfaces[parameters.mSurface];
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    if ( ( surface.mGeometry.w & kWaterRiver ) != 0 ) {
        return GetRiverVaryings( surface, camera, vertexID );
    }

    bool ocean = ( surface.mGeometry.w & 64u ) != 0;
    bool quadtree = ( surface.mGeometry.w & kWaterQuadtreeGeometry ) != 0;

    // Quadtree planes draw patches without an index buffer: six vertices per quad. Otherwise
    // the index buffer names a point of the plane's grid.
    float2 grid;
    float2 gridSize;
    WaterPatch patch = (WaterPatch)0;
    if ( quadtree ) {
        patch = LoadWaterPatch( surface, instanceID );
        uint quad = vertexID / 6;
        grid = float2( uint2( quad % kWaterPatchQuads, quad / kWaterPatchQuads ) + kWaterQuadCorners[vertexID % 6] );
        gridSize = kWaterPatchQuads;
    }
    else {
        BufferReference<uint> indices = ( BufferReference<uint> )parameters.mIndices;
        uint index = indices[surface.mGeometry.y + vertexID];
        grid = float2( index % surface.mGeometry.z, index / surface.mGeometry.z );
        gridSize = float2( surface.mGeometry.z, surface.mCoast.w ) - 1;
    }
    float3 rest = quadtree ? GetWaterPatchRest( surface, patch, grid ) : GetWaterGridRest( surface, camera, grid / max( gridSize, 1 ) );
    // Neighbouring rest positions measure the actual nonuniform mesh footprint.
    // The projected and finite paths share this criterion instead of a fixed
    // distance fade, which previously erased geometric waves beyond 800 metres.
    //
    // Shore attenuation uses the smallest wave weight over the vertex and its four neighbours:
    // a coarse triangle that straddles the shoreline would otherwise keep full waves at its deep
    // corners and none at its shallow ones, and stretch into a wall standing on the beach.
    float meshFootprint = 0;
    float waveWeight = WaterWaveWeight( surface, rest.xz );
    for ( uint axis = 0; axis < 2; ++axis ) {
        float2 offset = axis == 0 ? float2( 1, 0 ) : float2( 0, 1 );
        float2 lower = max( grid - offset, 0 );
        float2 upper = min( grid + offset, gridSize );
        float3 before = quadtree ? GetWaterPatchRest( surface, patch, lower ) : GetWaterGridRest( surface, camera, lower / max( gridSize, 1 ) );
        float3 after = quadtree ? GetWaterPatchRest( surface, patch, upper ) : GetWaterGridRest( surface, camera, upper / max( gridSize, 1 ) );
        meshFootprint = max( meshFootprint, max( length( rest - before ), length( after - rest ) ) );
        waveWeight = min( waveWeight, min( WaterWaveWeight( surface, before.xz ), WaterWaveWeight( surface, after.xz ) ) );
    }
    float3 position;
    float3 tangentX;
    float3 tangentZ;
    if ( surface.mSimulation.z == kWaterSimulationFft ) {
        position = rest + GetWaterFftDisplacement( surface, parameters.mFftDisplacement, rest.xz, meshFootprint );
    }
    else {
        EvaluateWater( rest, surface, parameters.mWaves, position, tangentX, tangentZ );
    }

    float fade = 1;
    if ( ocean ) {
        // Fixed borders prevent displaced screen-grid edges opening holes.
        if ( any( grid <= 0 ) || any( grid >= gridSize ) ) {
            fade = 0;
        }
    }
    position = rest + ( position - rest ) * waveWeight * fade;

    position.y += WaterInteractionHeight( surface, rest.xz ) * fade;

    float4 worldPosition = mul( surface.mWorld, float4( position, 1 ) );

    WaterVaryings output;
    output.mPosition = CameraClipPosition( worldPosition, camera );
    output.mWorldPosition = worldPosition.xyz;
    output.mRestPosition = rest.xz;
    output.mMeshFootprint = meshFootprint;
    // Rest-grid coordinates stick to the moving mesh, including lateral motion. Quadtree grid
    // lines follow each patch's own cells.
    output.mGrid = ocean ? rest.xz : quadtree ? rest.xz / ( patch.mArea.z / kWaterPatchQuads ) : grid;
    output.mFlow = 0;
    output.mPlace = 0;
    output.mJoin = 0;
    return output;
}
