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

// Colours a UI pixel, as GameUi_Frag.slang.

#include "base/CompatibilityGameUi.slang"

[[vk::binding( 1, 0 )]] Texture2D picture : register( t1 );
[[vk::binding( 2, 0 )]] SamplerState pictureSampler : register( s2 );
[[vk::binding( 3, 0 )]] Texture2D clipMask : register( t3 );

[shader( "fragment" )]
float4 main( GameUiVaryings input ) : SV_Target0 {
    GameUiDraw draw = parameters.mDraw;
    float4 texel = picture.Sample( pictureSampler, input.mUv );

    if ( !IsGameUiPixelShown( draw, input, clipMask ) ) {
        discard;
    }

    float4 color = input.mColor;

    if ( draw.mTexture != kGameUiNone ) {
        color *= GetGameUiTexel( draw, texel );
    }

    if ( draw.mGradient != kGameUiNone ) {
        color *= MixGameUiStops( parameters.mGradient, GameUiGradientT( parameters.mGradient, input.mUv ) );
    }

    return color;
}
