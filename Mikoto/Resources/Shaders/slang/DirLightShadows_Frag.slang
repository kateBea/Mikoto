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

// Apply material coverage and sidedness before accepting a shadow-map fragment. This preserves
// cutout holes in the depth map used by light visibility queries.

#pragma once

#include "base/LightInfo.slang"
#include "base/ShadowCoveragePixel.slang"

[shader( "fragment" )]
float main( ShadowVertexOutput input, bool frontFacing : SV_IsFrontFace ) : SV_Depth {
    if ( IsShadowCoverageOpen( input, frontFacing ) ) {
        discard;
    }

    if ( input.mLightType == LIGHT_TYPE_DIRECTIONAL ) {
        return input.mPosition.z;
    }

    float depth = LocalShadowDepth( input.mWorldPosition, input.mLightPositionRange );
    if ( depth >= 1.0 ) {
        discard;
    }

    return depth;
}
