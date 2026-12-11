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

// Convert nearest-seed distance into antialiased selection-outline coverage. Width and color
// come from the viewport outline settings.

#pragma once

#include "Memory_Helpers.slang"
#include "Outline_Helpers.slang"

struct DrawParams {
    float4 mColor;
    uint mSeeds;
    float mWidth;
    uint mInterior;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

// Outline coverage from the distance d to the nearest seed, with a one-pixel antialiased
// fringe (Golus): alpha = colour.a * saturate( width - d + 1 ). Output is premultiplied.
float4 EvaluateOutline( int2 pixel, float2 sampleUV ) {
    float2 encoded = textures[parameters.mSeeds].Load( int3( pixel, 0 ) ).rg;
    if ( !IsOutlineSeedValid( encoded ) ) {
        discard;
    }

    uint width;
    uint height;
    textures[parameters.mSeeds].GetDimensions( width, height );
    float2 dimensions = float2( width, height );
    float2 nearest = DecodeOutlineSeed( encoded, dimensions );
    float distance = length( sampleUV * dimensions - nearest );

    float alpha = parameters.mColor.a * saturate( parameters.mWidth - distance + 1.0f );
    if ( alpha <= 0.0f ) {
        discard;
    }

    // Premultiply before MSAA resolve to avoid dark fringes from uncovered samples.
    return float4( parameters.mColor.rgb * alpha, alpha );
}
