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

// Pull mesh geometry and transform it into the selected shadow-map view. Instance transforms,
// skinning and foliage deformation must agree with the color/depth passes.

#include "base/ShadowOpaque_Helpers.slang"
#include "base/LightInfo.slang"

[shader( "fragment" )]
float main( ShadowOpaqueOutput input, bool frontFacing : SV_IsFrontFace ) : SV_Depth {
    // Winding still matters for one-sided and mirrored casters. Alpha coverage
    // belongs to the general pipeline; this batch contains only opaque materials.
    if ( MaterialBackfaceDiscard( input.mFaceFlags, frontFacing ) ) {
        discard;
    }
    if ( input.mLightType == LIGHT_TYPE_DIRECTIONAL ) {
        return input.mPosition.z;
    }
    // Keep point/spot depth radial, matching their existing shadow receivers.
    float depth = LocalShadowDepth( input.mWorldPosition, input.mLightPositionRange );
    if ( depth >= 1.0 ) {
        discard;
    }
    return depth;
}
