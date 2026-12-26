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

// Tiles in which a surface has layers: a coat, fuzz, a thin film, an anisotropic highlight, light through it ( base/LightingPass.slang ).

#include "base/LightingPass.slang"

[shader( "compute" )]
[numthreads( kSurfaceTileSize, kSurfaceTileSize, 1 )]
void main( uint3 group : SV_GroupID, uint3 lane : SV_GroupThreadID ) {
    LightSurfaceTile( group.xy, lane.xy, kLightingLayered );
}
