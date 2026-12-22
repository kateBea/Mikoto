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

// Marks the edges of every outlined group as jump-flood seeds, at subpixel positions with MSAA.
// A group's edge is where the background or a lower group begins: where two groups touch, only
// the higher one seeds, and its line falls over the lower one.

#pragma once

#include "base/Memory_Helpers.slang"
#include "base/Outline_Helpers.slang"

// Matches OutlineModule::RegisterSeeds.
struct DrawParams {
    uint mSilhouette;
};
MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) silhouettes;

static const float kFullCoverage = 0.99f;
static const float kNoCoverage = 0.01f;
static const float kNoGradient = 0.005f;

[shader( "fragment" )]
float2 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    int2 pixel = int2( position.xy );
    OutlineMask center = DecodeOutlineMask( silhouettes[parameters.mSilhouette].Load( int3( pixel, 0 ) ) );
    if ( center.mCoverage < kNoCoverage ) {
        return kInvalidOutlineSeed;
    }

    uint width;
    uint height;
    silhouettes[parameters.mSilhouette].GetDimensions( width, height );
    int2 dimensions = int2( width, height );

    // How much of each neighbour this group fills, as far as this group can tell: a higher
    // group hides it, a lower one or the background ends it.
    // Matrix indexing follows the source algorithm: first index is x, second is y.
    float3x3 coverage;
    float least = 1.0f;
    [unroll]
    for ( int x = 0; x < 3; ++x ) {
        [unroll]
        for ( int y = 0; y < 3; ++y ) {
            int2 tap = clamp( pixel + int2( x - 1, y - 1 ), int2( 0 ), dimensions - 1 );
            OutlineMask mask = DecodeOutlineMask( silhouettes[parameters.mSilhouette].Load( int3( tap, 0 ) ) );
            coverage[x][y] = mask.mGroup > center.mGroup ? 1.0f : mask.mGroup == center.mGroup ? mask.mCoverage : 0.0f;
            least = min( least, coverage[x][y] );
        }
    }

    if ( least > kFullCoverage ) {
        return kInvalidOutlineSeed;
    }
    if ( center.mCoverage > kFullCoverage ) {
        return EncodeOutlineSeed( position.xy, float2( dimensions ) );
    }

    // Sobel estimates the direction towards the covered interior.
    float2 direction = -float2(
        coverage[0][0] + 2.0f * coverage[0][1] + coverage[0][2] -
        coverage[2][0] - 2.0f * coverage[2][1] - coverage[2][2],
        coverage[0][0] + 2.0f * coverage[1][0] + coverage[2][0] -
        coverage[0][2] - 2.0f * coverage[1][2] - coverage[2][2] );

    // Isolated subpixel dots/lines have no reliable gradient. Keep their seeds.
    if ( all( abs( direction ) <= float2( kNoGradient ) ) ) {
        return EncodeOutlineSeed( position.xy, float2( dimensions ) );
    }
    float2 edgePosition = position.xy + normalize( direction ) * ( 1.0f - center.mCoverage );
    return EncodeOutlineSeed( edgePosition, float2( dimensions ) );
}
