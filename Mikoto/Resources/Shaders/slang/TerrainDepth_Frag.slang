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

#include "base/DecalBuffer_Helpers.slang"
#include "base/Lighting_Helpers.slang"
#include "base/TerrainVertex_Helpers.slang"

// Terrain cutout coverage, shared by the depth-only entry and the variant that
// also marks visibility-buffer pixels (TerrainDepthVisibility_Frag).
bool IsTerrainDepthCovered( TerrainVaryings input ) {
    if ( IsTerrainOpen( GetDrawnTerrain(), input.mUv ) ) {
        return false;
    }

    TerrainSurfaceData surface = LoadBufferValue<TerrainSurfaceData>( parameters.mSurface, 0 );
    if ( ( surface.mGraph.mConnectedMask & GraphOpacity ) == 0 ) {
        return true;
    }

    MaterialGraphInputs graphInput = GetMaterialGraphInputs( input.mUv, input.mWorld, normalize( input.mNormal ), float4( 1 ) );
    graphInput.mUvDx = ddx( input.mUv );
    graphInput.mUvDy = ddy( input.mUv );
    graphInput.mPositionDx = ddx( input.mWorld );
    graphInput.mPositionDy = ddy( input.mWorld );
    SetMaterialGraphTangentFrame( graphInput, graphInput.mUvDx, graphInput.mUvDy, graphInput.mPositionDx, graphInput.mPositionDy );

    MaterialGraphResult graph = EvaluateMaterialGraph( surface.mGraph, graphInput, terrainSamplers[surface.mControls.x], GraphOpacity );

    // Landscape rendering is opaque/cutout; fractional blending is not a
    // terrain draw mode. Use the same midpoint cutoff in depth and color.
    static const float kTerrainOpacityCutoff = .5;
    return graph.mColorOpacity.a >= kTerrainOpacityCutoff;
}

#if !defined( MKT_TERRAIN_DEPTH_VISIBILITY )
// The depth prepass colour over the terrain, its decal layers in alpha ( DecalBuffer_Comp ).
[shader( "fragment" )]
float4 main( TerrainVaryings input ) : SV_Target0 {
    if ( !IsTerrainDepthCovered( input ) ) {
        discard;
    }

    TerrainSurfaceData surface = LoadBufferValue<TerrainSurfaceData>( parameters.mSurface, 0 );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    return GetDepthPrepassColor( LinearDepth( input.mPosition.z, camera.mPlanes.xy ), camera.mPlanes.xy, GetTerrainDecalLayers( surface ) );
}
#endif
