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

#include "base/ImGui_Helpers.slang"
#include "base/NormalMap_Helpers.slang"
#include "base/Srgb_Helpers.slang"
#include "base/Text_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

float4 GetLetterColor( ImGuiVaryings input ) {
    ImGuiGlyph glyph = ( ( BufferReference<ImGuiGlyph> )parameters.mGlyphs )[input.mGlyph];

    // Derivatives first: a branch must not skip them for part of a pixel quad.
    float2 em = input.mUv;

    if ( glyph.mPage == kImGuiNoGlyph ) {
        return float4( 0.0 );
    }

    GlyphRecord record = ( GlyphRecord )0;
    record.mBandTransform = glyph.mBandTransform;
    record.mBands = glyph.mBands;
    record.mCurves = LoadBufferValue<uint>( parameters.mPages, glyph.mPage * 2 * sizeof( uint ) );
    record.mBandTexture = LoadBufferValue<uint>( parameters.mPages, ( glyph.mPage * 2 + 1 ) * sizeof( uint ) );

    // The window's image holds encoded colours.
    float coverage = EncodeCoverage( GetGlyphCoverage( record, em ), input.mColor.rgb );
    return float4( input.mColor.rgb, input.mColor.a * coverage );
}

// The texel as the window's image stores colours: encoded, and all three channels in use.
float4 GetPictureTexel( ImGuiVaryings input ) {
    float4 texel = textures[NonUniformResourceIndex( parameters.mTextureID )].Sample( samplers[parameters.mSamplerID], input.mUv );

    switch ( parameters.mEncoding ) {
        case kImGuiLinearColor:
            return float4( EncodeSrgb( texel.rgb ), texel.a );

        case kImGuiNormalMap:
            return float4( UnpackNormal( texel.xy ) * 0.5 + 0.5, 1.0 );

        case kImGuiSingleChannel:
            return float4( texel.rrr, 1.0 );

        default:
            return texel;
    }
}

float4 GetPictureColor( ImGuiVaryings input ) {
    float4 texel = GetPictureTexel( input );

    switch ( parameters.mChannels ) {
        case kImGuiRedChannel:
            texel = float4( texel.rrr, 1.0 );
            break;

        case kImGuiGreenChannel:
            texel = float4( texel.ggg, 1.0 );
            break;

        case kImGuiBlueChannel:
            texel = float4( texel.bbb, 1.0 );
            break;

        case kImGuiAlphaChannel:
            texel = float4( texel.aaa, 1.0 );
            break;

        case kImGuiOpaqueColor:
            texel.a = 1.0;
            break;

        default:
            break;
    }

    return input.mColor * texel;
}

[shader( "fragment" )]
float4 main( ImGuiVaryings input ) : SV_Target0 {
    if ( input.mGlyph != kImGuiNoGlyph ) {
        return GetLetterColor( input );
    }

    return GetPictureColor( input );
}
