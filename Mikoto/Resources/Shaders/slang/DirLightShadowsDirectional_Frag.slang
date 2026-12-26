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

// Directional variant of DirLightShadows_Frag. Material coverage and sidedness
// still reject fragments, but depth is the rasterizer's projected z, so nothing
// is exported through SV_Depth. Exporting depth disables early depth testing and
// depth compression for the whole draw; DirLightShadows_Frag keeps that path for
// the radial depth of point and spot lights.

#pragma once

#include "base/ShadowCoveragePixel.slang"

[shader( "fragment" )]
void main( ShadowVertexOutput input, bool frontFacing : SV_IsFrontFace ) {
    if ( IsShadowCoverageOpen( input, frontFacing ) ) {
        discard;
    }
}
