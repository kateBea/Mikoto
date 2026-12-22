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

// Writes a flat actor's number, leaving out the transparent texels of a sprite.

#include "base/ActorQuad_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

// Alpha below which a sprite's texel counts as empty.
static const float kEmptyAlpha = 0.1f;

[shader( "fragment" )]
uint main( ActorQuadVaryings input ) : SV_Target0 {
    if ( input.mTexture != kNoActorTexture &&
         textures[NonUniformResourceIndex( input.mTexture )].Sample( samplers[parameters.mSampler], input.mUv ).a < kEmptyAlpha ) {
        discard;
    }

    return input.mValue;
}
