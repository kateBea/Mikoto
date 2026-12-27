// Copyright (C) 2016-2021, Intel Corporation
// Copyright 2026 ケイト
// SPDX-License-Identifier: MIT
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#pragma once

// GTAO slice integration, slope-aware edges, Hilbert/R2 sampling and depth
// prefiltering adapted from Intel XeGTAO (Filip Strugar and Steve Mccalla):
// https://github.com/GameTechDev/XeGTAO/blob/a5b1686c7ea37788eeb3576b5be47f7c03db532c/Source/Rendering/Shaders/XeGTAO.hlsli
// Original GTAO/GTSO derivation, Jimenez et al., Algorithm 1:
// https://www.activision.com/cdn/research/Practical_Real_Time_Strategies_for_Accurate_Indirect_Occlusion_NEW%20VERSION_COLOR.pdf
// Mikoto uses full float precision, right-handed view space (-Z forward),
// separate graph textures for the depth levels and exact acos instead of the
// upstream approximation. It retains scalar visibility, without bent normals.

static const uint kGtaoDepthLevelCount = 5u;
static const uint kGtaoGroupSize = 8u;
static const float kGtaoPi = 3.141592653589793;
static const float kGtaoHalfPi = kGtaoPi * 0.5;
static const float kGtaoDirectionEpsilon = 1e-6;
static const float kGtaoDistanceSquaredEpsilon = 1e-10;
static const float kGtaoMinimumSampleOffset = 1.3;
static const float kGtaoDepthBias = 0.99999;
static const float kGtaoDepthFilterRadiusScale = 0.75;
static const float kGtaoProjectedNormalBias = 0.05;
static const float kGtaoMinimumVisibility = 0.03;
static const float kGtaoGoldenRatioConjugate = 0.6180339887498948482;
// XeGTAO's compensation when the projected sphere becomes subpixel-sized.
static const float kGtaoSmallRadiusStart = 10.0;
static const float kGtaoSmallRadiusRange = 100.0;
static const float kGtaoSmallRadiusWeight = 0.5;

static const uint kGtaoHilbertSize = 64u;
static const uint kGtaoFrameStride = 288u;
static const float2 kGtaoR2Sequence = float2( 0.75487766624669276, 0.56984029099805327 );

// Index of a pixel along a 64x64 Hilbert curve. Each level picks one of four quadrants,
// adds quadrant * level^2 and rotates/flips the remaining position into that quadrant's frame.
uint GetGtaoHilbertIndex( uint2 pixel ) {
    uint2 position = pixel % kGtaoHilbertSize;
    uint index = 0;

    for ( uint level = kGtaoHilbertSize / 2u; level > 0; level /= 2u ) {
        uint regionX = ( position.x & level ) != 0;
        uint regionY = ( position.y & level ) != 0;
        index += level * level * ( ( 3u * regionX ) ^ regionY );

        if ( regionY == 0 ) {
            if ( regionX != 0 ) {
                position = ( kGtaoHilbertSize - 1u ) - position;
            }
            position = position.yx;
        }
    }

    return index;
}

// R2 low-discrepancy noise along the Hilbert curve: u = frac( 0.5 + i * ( 1 / phi_2, 1 / phi_2^2 ) ),
// with phi_2 the plastic number. Neighbouring pixels get well-separated slice angles and offsets.
// Where something averages frames, each takes another stretch of the sequence, as upstream does:
// https://github.com/GameTechDev/XeGTAO/blob/a5b1686c7ea37788eeb3576b5be47f7c03db532c/Source/Rendering/Shaders/vaGTAO.hlsl#L73
float2 GetGtaoNoise( uint2 pixel, uint frame ) {
    return frac( 0.5 + float( GetGtaoHilbertIndex( pixel ) + kGtaoFrameStride * frame ) * kGtaoR2Sequence );
}

// View-space position from a UV and a positive linear depth d. Unproject any point on
// the pixel's ray, then scale it to z = -d (perspective) or replace z (orthographic).
float3 GetGtaoViewPosition( float2 uv, float positiveDepth, float4x4 inverseProjection, bool isOrthographic ) {
    float2 ndc = uv * float2( 2.0, -2.0 ) + float2( -1.0, 1.0 );
    float4 point = mul( inverseProjection, float4( ndc, 0.5, 1.0 ) );
    point.xyz /= point.w;

    if ( isOrthographic ) {
        return float3( point.xy, -positiveDepth );
    }

    return point.xyz * ( -positiveDepth / point.z );
}

// Depth mip filter (XeGTAO_DepthMIPFilter). With d_max the farthest of four depths:
//
//   w_i = saturate( 1 - ( d_max - d_i ) / ( 0.75 * radius * falloff ) ),   d = sum( w_i d_i ) / sum( w_i )
//
// Favouring the far side of a discontinuity reduces foreground halos. Empty G-buffer
// pixels (depth 0) carry no weight.
float FilterGtaoDepths( float4 depths, float effectRadius, float falloffRange ) {
    float farthest = max( max( depths.x, depths.y ), max( depths.z, depths.w ) );
    if ( farthest <= 0.0 ) {
        return 0.0;
    }

    float range = kGtaoDepthFilterRadiusScale * effectRadius * falloffRange;
    float4 weights = saturate( 1.0 - ( farthest - depths ) / range );
    weights *= select( depths > 0.0, float4( 1 ), float4( 0 ) );

    return dot( depths, weights ) / dot( weights, float4( 1 ) );
}

// Left/right/top/bottom visibility across pixel boundaries. Each neighbour difference
// delta is compared flat and against the local slope s (half the opposite differences):
//
//   edge = saturate( 1.25 - min( |delta|, |delta +- s| ) / ( 0.011 * d_center ) )
//
// so sloped surfaces are not false edges. Missing neighbours (depth 0) are edges.
static const float kGtaoEdgeDepthScale = 0.011;
static const float kGtaoEdgeThreshold = 1.25;
static const float kGtaoEdgeQuantizationScale = 2.9;
static const uint kGtaoEdgeBitCount = 2u;
static const uint kGtaoEdgeMask = 3u;

float4 GetGtaoEdges( float center, float4 neighbors ) {
    float4 difference = neighbors - center;
    float2 slope = float2( difference.y - difference.x, difference.w - difference.z ) * 0.5;
    float4 adjusted = difference + float4( slope.x, -slope.x, slope.y, -slope.y );

    float4 edges = saturate( kGtaoEdgeThreshold - min( abs( difference ), abs( adjusted ) ) / ( center * kGtaoEdgeDepthScale ) );
    return edges * select( neighbors > 0.0, float4( 1 ), float4( 0 ) );
}

// Four edge weights, 2 bits each (0, 1/3, 2/3, 1), packed as LLRRTTBB.
float PackGtaoEdges( float4 edges ) {
    uint4 quantized = uint4( round( saturate( edges ) * kGtaoEdgeQuantizationScale ) );
    uint packed = ( quantized.x << ( kGtaoEdgeBitCount * 3u ) ) |
                  ( quantized.y << ( kGtaoEdgeBitCount * 2u ) ) |
                  ( quantized.z << kGtaoEdgeBitCount ) | quantized.w;
    // 0..255 is exactly representable in R32_FLOAT. Do not reinterpret these
    // integers as float bits; that would produce denormals rather than weights.
    return float( packed );
}

float4 UnpackGtaoEdges( float value ) {
    uint packed = uint( value );
    return float4( ( packed >> ( kGtaoEdgeBitCount * 3u ) ) & kGtaoEdgeMask,
        ( packed >> ( kGtaoEdgeBitCount * 2u ) ) & kGtaoEdgeMask,
        ( packed >> kGtaoEdgeBitCount ) & kGtaoEdgeMask, packed & kGtaoEdgeMask ) / float( kGtaoEdgeMask );
}

// Closed-form cosine-weighted arc integral in the slice plane (Algorithm 1), for
// horizon angle h and projected normal angle n:
//
//   a( h ) = ( cos n + 2 h sin n - cos( 2 h - n ) ) / 4
//
// This is the radiometric integration step, not a count of occluded samples.
float IntegrateGtaoCosineWeightedArc( float horizonAngle, float normalAngle, float cosNormalAngle ) {
    return ( cosNormalAngle + 2.0 * horizonAngle * sin( normalAngle ) -
        cos( 2.0 * horizonAngle - normalAngle ) ) * 0.25;
}
