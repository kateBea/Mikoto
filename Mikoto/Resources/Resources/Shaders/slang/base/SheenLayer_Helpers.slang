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

#include "SheenBRDF_Helpers.slang"

// Directional albedo E( n.v, roughness ) of the sheen lobe from the precomputed LUT
// (SheenAlbedo_Comp): channel 0 for Charlie visibility, 1 for Ashikhmin. Manual bilinear
// filtering on texel centres, so any sampler state gives the same result.
float GetSheenDirectionalAlbedo( Texture2D lookup, float normalView, float roughness, bool useSimplerVisibilityTerm ) {
    uint width;
    uint height;
    lookup.GetDimensions( width, height );

    float2 coordinate = clamp( float2( normalView, roughness ) * float2( width, height ) - 0.5,
        float2( 0 ), float2( width - 1, height - 1 ) );
    int2 lower = int2( floor( coordinate ) );
    int2 upper = min( lower + 1, int2( width - 1, height - 1 ) );
    float2 fraction = frac( coordinate );
    uint channel = useSimplerVisibilityTerm ? 1u : 0u;

    return lerp( lerp( lookup.Load( int3( lower, 0 ) )[channel], lookup.Load( int3( upper.x, lower.y, 0 ) )[channel], fraction.x ),
        lerp( lookup.Load( int3( lower.x, upper.y, 0 ) )[channel], lookup.Load( int3( upper, 0 ) )[channel], fraction.x ), fraction.y );
}

// The empirical Charlie fit can integrate above one for nearly smooth,
// grazing configurations, even with the Khronos sample's visibility bound.
// Normalize that lobe by its measured albedo instead of clamping lit radiance.
// This is a Mikoto energy-stability adaptation; the simpler option retains the
// unnormalized Ashikhmin response and its documented conservation tradeoff.
float GetSheenLobeScale( float directionalAlbedo, bool useSimplerVisibilityTerm ) {
    return useSimplerVisibilityTerm ? 1.0 : 1.0 / max( directionalAlbedo, 1.0 );
}

// Khronos albedo scaling of the layers below the sheen:
//
//   scale = 1 - max_rgb( sheenColor ) E( n.v ) lobeScale
//
// The view-only scaling applies to both direct and IBL lighting.
float GetSheenBaseScale( float3 color, float directionalAlbedo, bool useSimplerVisibilityTerm = false ) {
    float reflected = directionalAlbedo * GetSheenLobeScale( directionalAlbedo, useSimplerVisibilityTerm );

    return saturate( 1.0 - max( color.r, max( color.g, color.b ) ) * reflected );
}
