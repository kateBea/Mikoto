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

// The materials without a graph, over the tiles that show one ( base/SurfacePass.slang ).

#define MKT_PBR_WITHOUT_GRAPH

#include "base/SurfacePass.slang"

[shader( "compute" )]
[numthreads( kSurfaceTileSize, kSurfaceTileSize, 1 )]
void main( uint3 group : SV_GroupID, uint3 lane : SV_GroupThreadID ) {
    ShadeSurfaceTile( group.xy, lane.xy, kSurfaceMaterialPlain );
}
