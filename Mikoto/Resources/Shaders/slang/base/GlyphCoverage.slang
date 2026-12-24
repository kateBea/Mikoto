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

// Letters drawn from their curves. A glyph is evaluated in ems at each pixel: Slug gives its
// coverage, and the distance to its outline gives lines, shadows and light around it. The textures
// are parameters, so renderers with and without bindless tables share these functions. dx and dy are
// em's screen derivatives, taken by the caller before any branch.

#pragma once

#include "GlyphDistance.slang"
#include "SlugHorn.slang"

// Letters smaller than this many pixels an em take four samples a pixel: a box filter as wide as
// their strokes misses details inside one pixel.
static const float kSupersampledPixelsPerEm = 14.0;
static const uint kSupersampleSide = 2;

// Blending an encoded ( sRGB ) target mixes encoded values, which makes light letters thin and dark
// ones heavy. Full correction is the display's 2.2; less looks more even on small sizes.
static const float kTextBlendGamma = 1.4;
static const float3 kTextLightness = float3( 0.2126, 0.7152, 0.0722 );

// How much of the pixel the letter covers. bandRange: first header texel ( x, y ), last band ( x, y ).
float GetCurveCoverage( Texture2D curves, Texture2D<uint4> bands, float4 bandTransform, uint4 bandRange, float2 em, float2 dx, float2 dy ) {
    float2 footprint = max( abs( dx ) + abs( dy ), float2( 1e-7 ) );

    if ( max( footprint.x, footprint.y ) * kSupersampledPixelsPerEm <= 1.0 ) {
        return SlugHornRender( curves, bands, em, footprint, bandTransform, int2( bandRange.xy ), int2( bandRange.zw ) );
    }

    // The mean of the pixel's quarters.
    float coverage = 0.0;

    for ( uint y = 0; y < kSupersampleSide; ++y ) {
        for ( uint x = 0; x < kSupersampleSide; ++x ) {
            float2 offset = ( float2( x, y ) + 0.5 ) / float( kSupersampleSide ) - 0.5;
            coverage += SlugHornRender( curves, bands, em + offset.x * dx + offset.y * dy, footprint / float( kSupersampleSide ),
                                        bandTransform, int2( bandRange.xy ), int2( bandRange.zw ) );
        }
    }

    return coverage / float( kSupersampleSide * kSupersampleSide );
}

// The letter grown by a line of this width around it. Its curves are count of the plain list, from first on.
float GetCurveOutlineCoverage( Texture2D strokes, uint first, uint count, float2 em, float2 dx, float2 dy, float width ) {
    float reach = width + max( length( abs( dx ) + abs( dy ) ), 1e-7 );
    float2 nearest = GetNearestOutlinePoint( strokes, first, count, em, reach );
    float distance = length( nearest );
    float2 normal = distance > 1e-7 ? nearest / distance : float2( 1.0, 0.0 );
    float pixel = max( abs( dot( normal, dx ) ) + abs( dot( normal, dy ) ), 1e-7 );
    return saturate( 0.5 + ( width - distance ) / pixel );
}

// The letter with a soft edge, from inner inside the outline to outer outside it. coverage: the letter's own.
float GetCurveSoftCoverage( Texture2D strokes, uint first, uint count, float2 em, float coverage, float inner, float outer ) {
    float2 nearest = GetNearestOutlinePoint( strokes, first, count, em, max( inner, outer ) );
    float distance = coverage > 0.5 ? -length( nearest ) : length( nearest );
    return 1.0 - smoothstep( -inner, outer, distance );
}

// The letter over its line. Each covers its own part of the pixel, so their premultiplied colours
// add; the pipelines blend straight alpha.
float4 CompositeTextOutline( float fill, float outer, float4 color, float4 outline ) {
    float fillAlpha = fill * color.a;
    float lineAlpha = saturate( outer - fill ) * outline.a;
    float alpha = fillAlpha + lineAlpha;
    return float4( alpha > 0.0 ? ( color.rgb * fillAlpha + outline.rgb * lineAlpha ) / alpha : float3( 0.0 ), alpha );
}

// The coverage that gives, blended encoded, about what linear blending would: more for light
// letters, less for dark ones. What lies behind isn't known; it is taken as the opposite.
float EncodeCoverage( float coverage, float3 color ) {
    float light = pow( coverage, 1.0 / kTextBlendGamma );
    float dark = 1.0 - pow( 1.0 - coverage, 1.0 / kTextBlendGamma );
    return lerp( dark, light, saturate( dot( color, kTextLightness ) ) );
}
