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

#pragma once

#include "base/Thumbnail_Helpers.slang"

// PreviewDraw::mFlags.x is the material's AlphaMode.
static const float kAlphaModeMask = 1.0;
static const float kAlphaModeBlend = 2.0;

// Interleaved gradient noise ( Jimenez, "Next Generation Post Processing in Call of Duty:
// Advanced Warfare", SIGGRAPH 2014 ): a per-pixel threshold in [0, 1).
float InterleavedGradientNoise( float2 pixel ) {
    return frac( 52.9829189 * frac( dot( pixel, float2( 0.06711056, 0.00583715 ) ) ) );
}

[shader( "fragment" )]
void main( PreviewVertex input ) {
    PreviewDraw draw = ( ( BufferReference<PreviewDraw> )preview.mDraws )[preview.mDrawIndex];
    if ( draw.mFlags.x != kAlphaModeMask && draw.mFlags.x != kAlphaModeBlend ) {
        return;
    }
    float alpha = PreviewBaseColor( draw, input ).a;
    MaterialGraphInputs graphInput = GetSurfaceGraphInputs( input.mUv0, input.mWorld, normalize( input.mNormal ),
        input.mColor, ddx( input.mUv0 ), ddy( input.mUv0 ), ddx( input.mWorld ), ddy( input.mWorld ) );
    MaterialGraphResult graph = EvaluateMaterialGraph( draw.mGraph, graphInput,
        previewSamplers[preview.mSampler], GraphOpacity );
    if ( ( graph.mMask & GraphOpacity ) != 0 ) {
        alpha = saturate( graph.mColorOpacity.a );
    }
    // Masked surfaces cut at their cutoff. Blended ones cast hashed shadows: a texel is kept
    // with probability alpha, so filtered shadow lookups see coverage alpha ( stochastic
    // transparency, Enderton et al. 2010 ).
    float threshold = draw.mFlags.x == kAlphaModeBlend ? InterleavedGradientNoise( input.mPosition.xy ) : draw.mFlags.y;
    if ( alpha < threshold ) {
        discard;
    }
}
