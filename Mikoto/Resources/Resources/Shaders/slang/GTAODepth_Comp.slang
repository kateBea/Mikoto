// Copyright 2026 ケイト
// SPDX-License-Identifier: Apache-2.0

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/GTAO_Helpers.slang"

struct Parameters {
    uint mSource;
    uint mTarget;
    uint2 mSourceSize;
    uint2 mTargetSize;
    uint mCopyLinearDepth;
    float mEffectRadius;
    float mFalloffRange;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) gtaoDepthSources;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float> ) gtaoDepthTargets;

[shader( "compute" )]
[numthreads( kGtaoGroupSize, kGtaoGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 pixel = thread.xy;
    if ( any( pixel >= parameters.mTargetSize ) ) {
        return;
    }

    if ( parameters.mCopyLinearDepth != 0 ) {
        // The G-buffer stores right-handed view position, with background z=0.
        float depth = max( -gtaoDepthSources[parameters.mSource].Load( int3( pixel, 0 ) ).z, 0.0 );
        gtaoDepthTargets[parameters.mTarget][pixel] = depth;
        return;
    }

    // Ceil-sized reductions preserve the final row/column of odd viewports.
    // Duplicate border texels so a 1-pixel-wide tail has the correct average.
    uint2 source = pixel * 2u;
    uint2 maximum = parameters.mSourceSize - 1u;
    float4 depths = float4(
        gtaoDepthSources[parameters.mSource].Load( int3( min( source, maximum ), 0 ) ).r,
        gtaoDepthSources[parameters.mSource].Load( int3( min( source + uint2( 1, 0 ), maximum ), 0 ) ).r,
        gtaoDepthSources[parameters.mSource].Load( int3( min( source + uint2( 0, 1 ), maximum ), 0 ) ).r,
        gtaoDepthSources[parameters.mSource].Load( int3( min( source + uint2( 1, 1 ), maximum ), 0 ) ).r );
    gtaoDepthTargets[parameters.mTarget][pixel] = FilterGtaoDepths( depths, parameters.mEffectRadius, parameters.mFalloffRange );
}
