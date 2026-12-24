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

// The landscape in an actor mask, without its cut-out holes. The vertex stage is TerrainDepth_Vert.

#define MKT_TERRAIN_DEPTH_VISIBILITY
#include "TerrainDepth_Frag.slang"

[shader( "fragment" )]
uint main( TerrainVaryings input ) : SV_Target0 {
    if ( !IsTerrainDepthCovered( input ) ) {
        discard;
    }

    return parameters.mActor;
}
