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


// Shading less where little changes: in a tile of 8 x 8 pixels whose surface is even and whose light hardly
// differed in the last frame, light is worked out for one pixel of four. The others take it, each with its own
// color, so textures stay sharp.
//
// Yang and others, "Visually Lossless Content and Motion Adaptive Shading in Games", 2019, for choosing the rate by
// the last frame. https://www.nvidia.com/en-us/geforce/news/nvidia-adaptive-shading-a-deep-dive

#pragma once

#include "DeferredSurface.slang"
#include "SurfaceTiles.slang"

static const uint kRateQuadSide = 2;
static const uint kRateQuadsAcross = kSurfaceTileSize / kRateQuadSide;
static const uint kRateQuads = kRateQuadsAcross * kRateQuadsAcross;// in a tile
static const uint kRateTilesPerGroup = 4;                          // so that a group of 64 has no idle lanes

static const uint kRateEnabledBit = 1u << 0;
static const uint kRateHistoryBit = 1u << 1;// the last frame's tiles are there
static const uint kRateOffsetShift = 2;     // which pixel of four is lit, 2 bits

// Light may differ by this much between neighbors, in stops.
static const float kRateLeastChange = 0.06;
static const float kRateMostChange = 0.5;// what the tile's image holds as 1

static const float kRateLeastRoughness = 0.3;// smoother ones mirror something that isn't even
static const float kRateSameRoughness = 0.06;
static const float kRateSameMetalness = 0.1;
static const float kRateSameDistance = 0.02;

uint2 GetRateOffset( uint flags ) {
    uint offset = ( flags >> kRateOffsetShift ) & 3u;
    return uint2( offset & 1u, offset >> 1 );
}

/** How much of white light a surface gives back, roughly: the glossy part of what isn't metal is about 4 %. */
float3 GetSurfaceReflectance( uint4 surface ) {
    static const float kGlossy = 0.04;
    static const float kLeast = 0.02;
    float metalness = UnpackUnorm( surface.x, 24, 8 );
    return max( UnpackSurfaceColor( surface.x ) + kGlossy * ( 1.0 - metalness ), kLeast );
}

/** Everyday surfaces that neither glow nor have layers. */
bool CanShareLight( uint4 surface ) {
    return HasSurface( surface ) && !HasSurfaceLayers( surface ) && surface.w == 0 && GetPackedSurfaceModel( surface ) == SurfaceModelOpenPbr;
}
