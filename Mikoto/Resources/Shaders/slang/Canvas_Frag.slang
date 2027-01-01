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

// Colours a quad by its kind: a rounded shape, a sprite, frosted glass, a letter or the soft edge
// behind one. The pipelines blend the result by its alpha.

#include "base/Canvas_Helpers.slang"
#if defined( MKT_CANVAS_IN_SCENE )
#include "base/AirLight.slang"
#endif
#include "base/CanvasBlur.slang"
#include "base/CanvasShape.slang"
#include "base/PixelArt_Helpers.slang"
#include "base/Text_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

float4 GetCanvasGlyphColor( CanvasQuad quad, float2 em, float4 color ) {
    GlyphRecord glyph = ( ( BufferReference<GlyphRecord> )parameters.mGlyphs )[quad.mGlyph];
    float fill = GetGlyphCoverage( glyph, em );
    fill = parameters.mIsEncoded != 0 ? EncodeCoverage( fill, color.rgb ) : fill;

    if ( quad.mRounding <= 0.0 ) {
        return float4( color.rgb, color.a * fill );
    }

    float outer = max( fill, GetGlyphOutlineCoverage( glyph, em, quad.mRounding ) );
    return CompositeTextOutline( fill, outer, color, UnpackCanvasColor( quad.mTextureID ) );
}

#if defined( MKT_CANVAS_MATERIAL_GRAPH )
// A text's material graph gives its colour, before coverage. Its UVs run over each letter.
float4 GetCanvasGraphColor( CanvasVaryings input, uint record, float4 color ) {
    CanvasTextRecord text = ( ( BufferReference<CanvasTextRecord> )parameters.mTexts )[record - 1];
    MaterialGraphInputs graph = GetMaterialGraphInputs( input.mLocal, input.mWorldPosition, float3( 0.0, 0.0, 1.0 ), color );
    graph.mUvDx = ddx( input.mLocal );
    graph.mUvDy = ddy( input.mLocal );
    graph.mPositionDx = ddx( input.mWorldPosition );
    graph.mPositionDy = ddy( input.mWorldPosition );
    return ApplyMaterialGraphColor( color, EvaluateMaterialGraph( text.mGraph, graph, samplers[parameters.mSamplerID] ) );
}
#endif

float4 GetCanvasColor( CanvasVaryings input ) {
    CanvasQuad quad = ( ( BufferReference<CanvasQuad> )parameters.mQuads )[input.mIndex];
    float4 color = quad.mColor;

#if defined( MKT_CANVAS_MATERIAL_GRAPH )
    uint record = quad.mKind >> kCanvasRecordShift;
    color = record != 0 ? GetCanvasGraphColor( input, record, color ) : color;
#endif

    switch ( quad.mKind & kCanvasKindMask ) {
        case kCanvasGlyphQuad:
            return GetCanvasGlyphColor( quad, input.mUv, color );

        case kCanvasSoftGlyphQuad: {
            GlyphRecord glyph = ( ( BufferReference<GlyphRecord> )parameters.mGlyphs )[quad.mGlyph];
            return float4( color.rgb, color.a * GetGlyphSoftCoverage( glyph, input.mUv, quad.mBlur, quad.mStroke ) );
        }

        case kCanvasColorGlyphQuad: {
            // Emoji are premultiplied, which keeps dark fringes out of the filtering; the blend state wants straight alpha.
            float4 texel = textures[NonUniformResourceIndex( quad.mTextureID )].Sample( samplers[parameters.mSamplerID], input.mUv );
            return float4( texel.a > 0.0 ? texel.rgb / texel.a : float3( 0.0 ), color.a * texel.a );
        }

        case kCanvasBlurredQuad:
            color *= SampleCanvasBlur( textures[NonUniformResourceIndex( quad.mTextureID )], samplers[parameters.mSamplerID], input.mUv, quad.mBlur, input.mPosition.xy );
            break;

        case kCanvasSpriteQuad:
            color *= textures[NonUniformResourceIndex( quad.mTextureID )].Sample( samplers[parameters.mSamplerID], input.mUv );
            color.rgb += UnpackCanvasFlash( quad.mGlyph );
            break;

        case kCanvasPixelSpriteQuad:
            color *= SampleCanvasPixels( textures[NonUniformResourceIndex( quad.mTextureID )], samplers[parameters.mSamplerID], input.mUv, quad.mUv );
            color.rgb += UnpackCanvasFlash( quad.mGlyph );
            break;

        default:
            break;
    }

    color.a *= GetCanvasShapeCoverage( quad.mSize, quad.mRounding, quad.mStroke, input.mLocal );
    return color;
}

[shader( "fragment" )]
float4 main( CanvasVaryings input ) : SV_Target0 {
    float4 color = GetCanvasColor( input );

#if defined( MKT_CANVAS_IN_SCENE )
    // Text in the scene stands behind haze and fog like everything else.
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float2 uv = input.mPosition.xy / camera.mScreenDimensions.xy;
    float3 view = CameraViewFromDepth( camera, float2( uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0 ), input.mPosition.z );
    float distance = camera.mProjection[3][3] != 0.0 ? abs( view.z ) : length( view );
    color.rgb = ApplyAir( GetAirLight( camera.mAir, camera, uv, distance ), color.rgb );
#endif

    return color;
}
