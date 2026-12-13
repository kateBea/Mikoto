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

MKT_DECLARE_PUSH_CONSTANT( WaterParameters, parameters );

[shader( "vertex" )]
WaterVaryings main( uint vertexID : SV_VertexID ) {
    BufferReference<WaterSurface> surfaces = ( BufferReference<WaterSurface> )parameters.mSurfaces;
    WaterSurface surface = surfaces[parameters.mSurface];
    BufferReference<uint> indices = ( BufferReference<uint> )parameters.mIndices;
    uint index = indices[surface.mGeometry.y + vertexID];

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float2 grid = float2( index % surface.mGeometry.z, index / surface.mGeometry.z );
    bool ocean = ( surface.mGeometry.w & 64u ) != 0;
    float2 gridSize = float2( surface.mGeometry.z, surface.mCoast.w ) - 1;
    float3 rest = GetWaterGridRest( surface, camera, grid / max( gridSize, 1 ) );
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
        float3 before = GetWaterGridRest( surface, camera, max( grid - offset, 0 ) / max( gridSize, 1 ) );
        float3 after = GetWaterGridRest( surface, camera, min( grid + offset, gridSize ) / max( gridSize, 1 ) );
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
    // Rest-grid coordinates stick to the moving mesh, including lateral motion.
    output.mGrid = ocean ? rest.xz : grid;
    return output;
}
