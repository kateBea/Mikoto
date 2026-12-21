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

// Evaluate the canvas quad type, texture and shape coverage. Coverage modulates the uploaded
// tint before the pipeline blends the quad into the scene.

#include "base/Canvas_Helpers.slang"

// Slang 2026.17.1 can misattribute a macro immediately following an include.
// Keep these ordinary declarations first, including with unpatched SDK builds.
static const uint kCanvasSolidQuad = 0;
static const uint kCanvasGlyphQuad = 2;
static const uint kCanvasColorGlyphQuad = 3;
static const uint kCanvasBlurredQuad = 4;// frosted glass: the texture blurred where the quad covers it

// The frosted blur: kCanvasBlurSamples taps on a Vogel spiral over a disk of radius R texels
// ( mDistanceRange ), tap i at r_i = R sqrt( ( i + ½ ) / N ) and angle i · the golden angle, the
// spiral turned per pixel by interleaved gradient noise so its pattern dithers into a smooth blur.
// Taps weigh exp( −2 ( r / R )² ), a Gaussian of σ = R / 2. One pass, no intermediate targets.
// https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare ( interleaved gradient noise )
static const uint kCanvasBlurSamples = 24;
static const float kCanvasGoldenAngle = 2.39996323;
static const float kCanvasTwoPi = 6.28318531;

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

float4 SampleCanvasBlur( Texture2D image, SamplerState sampler, float2 uv, float radius, float2 pixel ) {
    uint width;
    uint height;
    image.GetDimensions( width, height );
    float2 texel = 1.0 / float2( width, height );
    float rotation = kCanvasTwoPi * frac( 52.9829189 * frac( dot( pixel, float2( 0.06711056, 0.00583715 ) ) ) );

    float4 sum = 0.0;
    float weights = 0.0;

    [unroll]
    for ( uint index = 0; index < kCanvasBlurSamples; ++index ) {
        float distance = sqrt( ( float( index ) + 0.5 ) / float( kCanvasBlurSamples ) );
        float angle = float( index ) * kCanvasGoldenAngle + rotation;
        float weight = exp( -2.0 * distance * distance );
        sum += weight * image.SampleLevel( sampler, uv + float2( cos( angle ), sin( angle ) ) * distance * radius * texel, 0 );
        weights += weight;
    }

    return sum / weights;
}

[shader( "fragment" )]
float4 main( CanvasVaryings input ) : SV_Target0 {
    CanvasQuad quad = ( ( BufferReference<CanvasQuad> )parameters.mQuads )[input.mIndex];

    float4 color = quad.mColor;

    if ( quad.mKind == kCanvasBlurredQuad ) {
        color *= SampleCanvasBlur( textures[quad.mTextureID], samplers[parameters.mSamplerID], input.mUv, quad.mDistanceRange, input.mPosition.xy );
    }
    else if ( quad.mKind != kCanvasSolidQuad ) {
        float4 texel = textures[quad.mTextureID].Sample( samplers[parameters.mSamplerID], input.mUv );
        if ( quad.mKind == kCanvasGlyphQuad ) {
            uint width;
            uint height;
            textures[quad.mTextureID].GetDimensions( width, height );
            float distance = max( min( texel.r, texel.g ), min( max( texel.r, texel.g ), texel.b ) );
            float2 unitRange = quad.mDistanceRange / float2( width, height );
            float range = max( 0.5 * dot( unitRange, 1 / max( fwidth( input.mUv ), float2( 1e-8 ) ) ), 1 );
            // A positive stroke expands the glyph in screen pixels for an outline underlay.
            color.a *= saturate( range * ( distance - 0.5 ) + 0.5 + quad.mStroke );
        } else if ( quad.mKind == kCanvasColorGlyphQuad ) {
            color = float4( texel.a > 0 ? texel.rgb / texel.a : float3( 0 ), color.a * texel.a );
        } else {
            color *= texel;
        }
    }

    if ( quad.mKind != kCanvasGlyphQuad && quad.mKind != kCanvasColorGlyphQuad ) {
        float radius = clamp( quad.mRounding, 0, min( quad.mSize.x, quad.mSize.y ) * 0.5 );
        float2 q = abs( ( input.mLocal - 0.5 ) * quad.mSize ) - quad.mSize * 0.5 + radius;
        float distance = length( max( q, float2( 0 ) ) ) + min( max( q.x, q.y ), 0 ) - radius;
        float edge = max( fwidth( distance ), 0.001 );
        color.a *= 1 - smoothstep( -edge, 0, distance );
        if ( quad.mStroke > 0 ) {
            color.a *= smoothstep( -quad.mStroke - edge, -quad.mStroke, distance );
        }
    }
    return color;
}
