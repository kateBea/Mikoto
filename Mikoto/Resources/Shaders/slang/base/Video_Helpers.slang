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

// A video screen's display structure, added where the surface is shaded: the pixel grid of an
// LCD or an LED wall up close, and brightness falling off at grazing angles. Everything else
// about the picture ( mapping, colour, the CRT look ) is composed once per frame on the GPU
// before shading ( VideoPresent_Comp ). Materials opt in with MaterialFeatureVideo.
//
// MaterialParameters::mVideoDisplay ( MeshMaterialInfo::mVideoDisplay ):
//   [0] bit 0 enabled, bits 1-2 the look ( kVideoLook* ),
//   [1] half2: the frame's size in texels, which span the screen's UV 0..1,
//   [2] half2: the grid's strength and the viewing-angle falloff.

#pragma once

#include "MaterialParameters.slang"
#include "Math_Helpers.slang"

static const uint kVideoLookShift = 1;
static const uint kVideoLookLcd = 1;
static const uint kVideoLookLed = 2;

// The grid shows fully where one texel covers kVideoGridFullPixels screen pixels and fades out
// by kVideoGridGonePixels, where it would only alias ( moiré ).
static const float kVideoGridFullPixels = 6.0;
static const float kVideoGridGonePixels = 2.0;

// LED emitters are discs of this radius in a texel ( a fraction of the cell ); dividing by their
// area keeps a texel's average brightness unchanged.
static const float kVideoLedRadius = 0.38;
static const float kVideoLedEdge = 0.06;

// LCD subpixels: three stripes per texel; times 3 keeps the average brightness.
static const float kVideoLcdStripes = 3.0;

float3 VideoLcdMask( float2 texel ) {
    // Each stripe is a triangle of width one third around its centre, so neighbours blend softly.
    const float x = frac( texel.x ) * kVideoLcdStripes;
    const float3 stripes = saturate( 1.0 - abs( x - float3( 0.5, 1.5, 2.5 ) ) );
    return stripes * kVideoLcdStripes / max( stripes.r + stripes.g + stripes.b, 1e-3 );
}

float VideoLedMask( float2 texel ) {
    const float distance = length( frac( texel ) - 0.5 );
    const float disc = 1.0 - smoothstep( kVideoLedRadius - kVideoLedEdge, kVideoLedRadius + kVideoLedEdge, distance );
    return disc / ( PI_Value * kVideoLedRadius * kVideoLedRadius );
}

/**
 * Scales a screen's emission by its display structure.
 * @param uvDx, uvDy Screen-space derivatives of uv, to fade the grid before it aliases.
 * @param NdotV Cosine between the surface normal and the direction to the viewer.
 */
float3 ApplyVideoDisplay( MaterialParameters material, float2 uv, float2 uvDx, float2 uvDy, float NdotV, float3 emission ) {
    if ( !HasMaterialFeature( material, MaterialFeatureVideo ) ) {
        return emission;
    }

    const uint look = ( material.mVideoDisplay[0] >> kVideoLookShift ) & 3u;
    const float2 size = f16tof32( uint2( material.mVideoDisplay[1], material.mVideoDisplay[1] >> 16 ) );
    const float2 settings = f16tof32( uint2( material.mVideoDisplay[2], material.mVideoDisplay[2] >> 16 ) );

    if ( look != 0 ) {
        // Screen pixels per texel, from how far one screen pixel moves in texels.
        const float texelsPerPixel = max( length( uvDx * size ), length( uvDy * size ) );
        const float pixelsPerTexel = 1.0 / max( texelsPerPixel, 1e-4 );
        const float visible = settings.x * saturate( ( pixelsPerTexel - kVideoGridGonePixels ) / ( kVideoGridFullPixels - kVideoGridGonePixels ) );
        const float2 texel = uv * size;
        const float3 mask = look == kVideoLookLed ? VideoLedMask( texel ).xxx : VideoLcdMask( texel );
        emission *= lerp( 1.0.xxx, mask, visible );
    }

    // Brightness falls with the square of the cosine at full falloff ( a cheap panel ).
    return emission * lerp( 1.0, NdotV * NdotV, settings.y );
}
