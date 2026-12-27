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

// Local exposure: the bright and the dark parts of a picture come toward its middle, so that a window and
// the room around it both show. The picture's brightness is split into a base, which is smooth but keeps
// its edges, and the detail over it; only the base is moved.
//
// The base comes from a bilateral grid: a coarse stack of pictures, one per brightness, blurred in all
// three directions. Things of different brightness lie in different layers, so they don't blur together:
// J. Chen, S. Paris, F. Durand, "Real-time Edge-Aware Image Processing with the Bilateral Grid", 2007
// https://groups.csail.mit.edu/graphics/bilagrid/bilagrid_web.pdf

#pragma once

// Mirrors LocalExposureModule. Brightness is log2 of the renderer's light.
static const uint kLocalLayers = 32;
static const float kLocalFirstLog = -24.0;
static const float kLocalLogRange = 40.0;

static const float kLocalSmallestWeight = 1e-4;
static const float kLocalMiddleGrey = 0.18;

float GetLocalLayer( float luminance ) {
    return saturate( ( log2( max( luminance, 1e-8 ) ) - kLocalFirstLog ) / kLocalLogRange );
}

/** What to multiply a pixel's color by.
 *  @p grid holds base times weight in x and weight in y.
 *  @p tiles is the picture's size in tiles of the grid, with their fractions.
 *  @p strength is how much of the shadows ( x ) and of the highlights ( y ) goes. */
float GetLocalExposure( Texture3D<float4> grid, SamplerState sampler, float2 uv, float2 tiles, float luminance, float exposure, float2 strength ) {
    uint3 size;
    grid.GetDimensions( size.x, size.y, size.z );

    float2 found = grid.SampleLevel( sampler, float3( uv * tiles / float2( size.xy ), GetLocalLayer( luminance ) ), 0.0 ).xy;

    if ( found.y < kLocalSmallestWeight ) {
        return 1.0;
    }

    // Stops over middle grey.
    float base = found.x / found.y * kLocalLogRange + kLocalFirstLog + log2( max( exposure, 1e-12 ) / kLocalMiddleGrey );
    return exp2( -base * ( base > 0.0 ? strength.y : strength.x ) );
}
