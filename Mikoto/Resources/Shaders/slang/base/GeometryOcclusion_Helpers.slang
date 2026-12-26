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

// Hi-Z occlusion records and the conservative screen rectangle of a world AABB.

#pragma once

#include "GeometryDraw_Helpers.slang"

static const uint kHiZBoxCorners = 8;
static const float kHiZDepthBias = 0.00002;
static const float kHiZPixelPadding = 1.0;

struct OcclusionBounds {
    float4 mCenter;
    float4 mExtent;
};

struct OcclusionFrame {
    float4x4 mViewProjection;
    uint2 mDimensions;
    uint mLevelCount;
    uint mEnabled;
};

// Conservative box projection/mip selection adapted from NVIDIA's Apache-2.0 sample:
// Copyright (c) 2024-2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// Modified for Slang, world AABBs, ordinary Z, top-left texture coordinates and
// four loads instead of a reversed-Z/min-reduction sampler.
// https://github.com/nvpro-samples/vk_lod_clusters/blob/main/shaders/culling.glsl
// Background and diagrams: https://www.rastergrid.com/blog/2010/10/hierarchical-z-map-based-occlusion-culling/
//
// Project the eight corners; the pixel rectangle is their UV bounds padded by one pixel and the
// depth is their nearest NDC z. Boxes crossing the near plane are reported as not testable.
bool GetOcclusionRectangle( OcclusionBounds bounds, OcclusionFrame frame,
    out uint2 minimumPixel, out uint2 maximumPixel, out float nearestDepth ) {
    minimumPixel = 0;
    maximumPixel = 0;
    nearestDepth = 1.0;
    if ( bounds.mExtent.w <= 0.0 ) {
        // Existing bounds mark animation/wind without trustworthy current bounds
        // as non-cullable. Visibility is safer than losing deformed geometry.
        return false;
    }

    float2 minimumUv = float2( 1.0 );
    float2 maximumUv = float2( 0.0 );
    for ( uint corner = 0; corner < kHiZBoxCorners; ++corner ) {
        float3 sign = float3( ( corner & 1 ) != 0 ? 1.0 : -1.0,
            ( corner & 2 ) != 0 ? 1.0 : -1.0, ( corner & 4 ) != 0 ? 1.0 : -1.0 );
        float4 clip = mul( frame.mViewProjection, float4( bounds.mCenter.xyz + sign * bounds.mExtent.xyz, 1.0 ) );
        if ( clip.w <= 0.0 || clip.z <= 0.0 ) {
            // Boxes crossing the eye/near plane need clipping, not a corner divide.
            // Keep them visible, as intersectFrustum does in the reference sample.
            return false;
        }

        float3 ndc = clip.xyz / clip.w;
        float2 uv = ndc.xy * float2( 0.5, -0.5 ) + 0.5;
        minimumUv = min( minimumUv, uv );
        maximumUv = max( maximumUv, uv );
        nearestDepth = min( nearestDepth, ndc.z );
    }

    float2 last = float2( frame.mDimensions - 1 );
    minimumPixel = uint2( clamp( floor( minimumUv * frame.mDimensions - kHiZPixelPadding ), 0.0, last ) );
    maximumPixel = uint2( clamp( floor( maximumUv * frame.mDimensions + kHiZPixelPadding ), 0.0, last ) );

    return true;
}

// The farthest depth over a pixel rectangle, from the level where it spans two texels. A mip rounds
// odd sizes down and its last texel covers what is left over ( GeometryHiZBuild_Comp ).
float GetFarthestDepth( Texture2D<float> pyramid, OcclusionFrame frame, uint2 minimumPixel, uint2 maximumPixel ) {
    uint2 extent = maximumPixel - minimumPixel + 1;
    uint level = min( uint( ceil( log2( float( max( extent.x, extent.y ) ) ) ) ), frame.mLevelCount - 1 );
    uint2 end = max( frame.mDimensions >> level, 1 ) - 1;
    uint2 first = min( minimumPixel >> level, end );
    uint2 last = min( maximumPixel >> level, end );

    float depth = pyramid.Load( int3( first, level ) );
    depth = max( depth, pyramid.Load( int3( last.x, first.y, level ) ) );
    depth = max( depth, pyramid.Load( int3( first.x, last.y, level ) ) );
    return max( depth, pyramid.Load( int3( last, level ) ) );
}
