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

// Terrain depth with the visibility buffer bound. Terrain has no mesh record,
// so covered pixels are marked foreign: the visibility-buffer shading pass then
// leaves them to the terrain colour pass instead of decoding a stale mesh ID.
// The foreign ID carries the terrain's decal layers for the resolve.

#define MKT_TERRAIN_DEPTH_VISIBILITY

#include "TerrainDepth_Frag.slang"
#include "base/VisibilityBuffer_Helpers.slang"

[shader( "fragment" )]
uint2 main( TerrainVaryings input ) : SV_Target0 {
    if ( !IsTerrainDepthCovered( input ) ) {
        discard;
    }

    return PackVisibilityForeign( GetTerrainDecalLayers( LoadBufferValue<TerrainSurfaceData>( parameters.mSurface, 0 ) ) );
}
