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

// Colours a UI pixel: the vertex colour, times the texture ( glyphs, images ) or the gradient,
// inside the draw's clip rectangle ( RmlUi's scissor, in the target's pixels ) and the clip mask,
// which holds rounded and rotated shapes in the image's own pixels. Everything is premultiplied, and the pipeline blends with ( one, one minus source alpha ).

#include "base/GameUi_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

[shader( "fragment" )]
float4 main( GameUiVaryings input ) : SV_Target0 {
    GameUiDraw draw = LoadGameUiDraw();

    if ( any( input.mPixel < draw.mClip.xy ) || any( input.mPixel >= draw.mClip.zw ) ) {
        discard;
    }

    if ( draw.mClipLevel != 0 && !IsInsideGameUiClip( textures[parameters.mClipMask], draw.mClipLevel, input.mPosition.xy ) ) {
        discard;
    }

    float4 color = input.mColor;

    if ( draw.mTexture != kGameUiNone ) {
        float4 texel = textures[draw.mTexture].Sample( samplers[parameters.mSamplerID], input.mUv );

        if ( ( draw.mTextureFlags & kGameUiTextureSrgb ) != 0 ) {
            texel.rgb = GameUiLinearToSrgb( texel.rgb );
        }

        if ( ( draw.mTextureFlags & kGameUiTexturePremultiply ) != 0 ) {
            texel.rgb *= texel.a;
        }

        color *= texel;
    }

    if ( draw.mGradient != kGameUiNone ) {
        GameUiGradient gradient = ( ( BufferReference<GameUiGradient> )parameters.mGradients )[draw.mGradient];
        color *= MixGameUiStops( gradient, GameUiGradientT( gradient, input.mUv ) );
    }

    return color;
}
