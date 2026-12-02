// Copyright (C) 2016-2021, Intel Corporation
// Copyright 2026 ケイト
// SPDX-License-Identifier: MIT
// Full MIT notice and edge encoding are in base/GTAO_Helpers.slang.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/GTAO_Helpers.slang"

struct Parameters {
    uint mSource;
    uint mTarget;
    uint mEdges;
    uint2 mDimensions;
    float mStrength;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) gtaoDenoiseSources;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float> ) gtaoDenoiseTargets;

float4 GetGtaoPixelEdges( int2 pixel ) {
    return UnpackGtaoEdges( gtaoDenoiseSources[parameters.mEdges].Load(
        int3( clamp( pixel, int2( 0 ), int2( parameters.mDimensions ) - 1 ), 0 ) ).r );
}

[shader( "compute" )]
[numthreads( kGtaoGroupSize, kGtaoGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 pixel = thread.xy;
    if ( any( pixel >= parameters.mDimensions ) ) {
        return;
    }

    // XeGTAO's edge-aware 3x3 reconstruction: cardinal taps require agreement
    // on both sides of the edge; diagonal taps connect through two valid paths.
    // Adaptation: one output pixel/thread and full-float AO, rather than packed
    // two-pixel gathers. No in-place filtering or hidden workgroup barriers.
    // https://github.com/GameTechDev/XeGTAO/blob/a5b1686c7ea37788eeb3576b5be47f7c03db532c/Source/Rendering/Shaders/XeGTAO.hlsli#L734
    int2 centerPixel = int2( pixel );
    float4 edges = GetGtaoPixelEdges( centerPixel );
    float4 left = GetGtaoPixelEdges( centerPixel + int2( -1, 0 ) );
    float4 right = GetGtaoPixelEdges( centerPixel + int2( 1, 0 ) );
    float4 top = GetGtaoPixelEdges( centerPixel + int2( 0, -1 ) );
    float4 bottom = GetGtaoPixelEdges( centerPixel + int2( 0, 1 ) );
    float4 cardinal = edges * float4( left.y, right.x, top.w, bottom.z );

    static const float kDiagonalPathWeight = 0.425;
    float4 diagonal = kDiagonalPathWeight * float4(
        cardinal.x * left.z * GetGtaoPixelEdges( centerPixel + int2( -1, -1 ) ).w +
            cardinal.z * top.x * GetGtaoPixelEdges( centerPixel + int2( -1, -1 ) ).y,
        cardinal.y * right.z * GetGtaoPixelEdges( centerPixel + int2( 1, -1 ) ).w +
            cardinal.z * top.y * GetGtaoPixelEdges( centerPixel + int2( 1, -1 ) ).x,
        cardinal.x * left.w * GetGtaoPixelEdges( centerPixel + int2( -1, 1 ) ).z +
            cardinal.w * bottom.x * GetGtaoPixelEdges( centerPixel + int2( -1, 1 ) ).y,
        cardinal.y * right.w * GetGtaoPixelEdges( centerPixel + int2( 1, 1 ) ).z +
            cardinal.w * bottom.y * GetGtaoPixelEdges( centerPixel + int2( 1, 1 ) ).x );

    static const uint kCardinalTapCount = 4u;
    static const uint kDenoiseTapCount = 8u;
    const int2 offsets[kDenoiseTapCount] = { int2( -1, 0 ), int2( 1, 0 ), int2( 0, -1 ), int2( 0, 1 ),
        int2( -1, -1 ), int2( 1, -1 ), int2( -1, 1 ), int2( 1, 1 ) };
    float center = gtaoDenoiseSources[parameters.mSource].Load( int3( pixel, 0 ) ).r;
    float total = center;
    float totalWeight = 1.0;
    for ( uint tap = 0; tap < kDenoiseTapCount; ++tap ) {
        float weight = tap < kCardinalTapCount ? cardinal[tap] : diagonal[tap - kCardinalTapCount];
        int2 neighbor = clamp( centerPixel + offsets[tap], int2( 0 ), int2( parameters.mDimensions ) - 1 );
        total += gtaoDenoiseSources[parameters.mSource].Load( int3( neighbor, 0 ) ).r * weight;
        totalWeight += weight;
    }
    gtaoDenoiseTargets[parameters.mTarget][pixel] = lerp( center, total / totalWeight, parameters.mStrength );
}
