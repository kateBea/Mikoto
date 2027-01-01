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

#include "base/CompatibilityCanvas.slang"
#include "../../slang/base/CanvasShape.slang"

#if defined( MKT_COMPATIBILITY_LETTERS )
#include "../../slang/base/GlyphCoverage.slang"

[[vk::binding( 1, 0 )]] Texture2D curves : register( t1 );
[[vk::binding( 3, 0 )]] Texture2D<uint4> bands : register( t3 );
[[vk::binding( 4, 0 )]] Texture2D strokes : register( t4 );

[shader( "fragment" )]
float4 main( CanvasVaryings input ) : SV_Target0 {
    float2 dx = ddx( input.UV );
    float2 dy = ddy( input.UV );
    float fill = GetCurveCoverage( curves, bands, input.BandTransform, input.Bands, input.UV, dx, dy );
    float4 color = input.Color;

    if ( input.Look.y == kSoftGlyphQuad ) {
        return float4( color.rgb, color.a * GetCurveSoftCoverage( strokes, input.Strokes.x, input.Strokes.y, input.UV, fill, asfloat( input.Look.z ), input.Shape.w ) );
    }

    float letter = canvas.IsEncoded != 0u ? EncodeCoverage( fill, color.rgb ) : fill;

    if ( input.Shape.z <= 0.0 ) {
        return float4( color.rgb, color.a * letter );
    }

    float outer = max( letter, GetCurveOutlineCoverage( strokes, input.Strokes.x, input.Strokes.y, input.UV, dx, dy, input.Shape.z ) );
    return CompositeTextOutline( letter, outer, color, UnpackCanvasColor( input.Look.x ) );
}
#else
// Shapes, pictures and emoji.
#include "../../slang/base/CanvasBlur.slang"
#include "../../slang/base/PixelArt_Helpers.slang"

[[vk::binding( 1, 0 )]] Texture2D picture : register( t1 );
[[vk::binding( 2, 0 )]] SamplerState pictureSampler : register( s2 );

[shader( "fragment" )]
float4 main( CanvasVaryings input ) : SV_Target0 {
    float4 texel = picture.Sample( pictureSampler, input.UV );
    float4 pixels = SampleCanvasPixels( picture, pictureSampler, input.UV, input.Rectangle );
    float shape = GetCanvasShapeCoverage( input.Shape.xy, input.Shape.z, input.Shape.w, input.Local );
    float4 color = input.Color;

    switch ( input.Look.y ) {
        case kColorGlyphQuad:
            // Emoji are premultiplied, which keeps dark fringes out of the filtering; the blend state wants straight alpha.
            return float4( texel.a > 0.0 ? texel.rgb / texel.a : float3( 0.0 ), color.a * texel.a );

        case kSpriteQuad:
            color *= texel;
            color.rgb += UnpackCanvasFlash( input.Look.w );
            break;

        case kPixelSpriteQuad:
            color *= pixels;
            color.rgb += UnpackCanvasFlash( input.Look.w );
            break;

        case kBlurredQuad:
            color *= SampleCanvasBlur( picture, pictureSampler, input.UV, asfloat( input.Look.z ), input.Position.xy );
            break;

        default:
            break;
    }

    return float4( color.rgb, color.a * shape );
}
#endif
