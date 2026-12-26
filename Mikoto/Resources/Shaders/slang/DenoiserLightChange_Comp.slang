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

// Where the light has changed since the last frame ( RayTracingModule::RegisterLightChangePass ). One path per
// block of pixels is traced twice: once now, and again next frame with the same numbers. The same path
// through an unchanged scene brings back exactly the same light, so any difference is a change.
// Neighbors sum what they found ( Nrd_Confidence_Comp ).
//
// After Schied et al., "Gradient Estimation for Real-Time Adaptive Temporal Filtering", HPG 2018:
// https://cg.ivd.kit.edu/atf.php

#define MKT_PATH_COMPUTE 1
#define MKT_INLINE_RAY_QUERIES 1
#define MKT_KNOWN_FIRST_HIT 1

#include "base/Luminance.slang"
#include "base/PathTracing_DenoiserOutput.slang"

static const uint kLightProbeBlock = 5;
static const uint kLightProbeGroupSize = 8;
static const uint kLightProbeSalt = 0x4c494748u;// "LIGH"
// Light from the scene's lamps, and once more around a corner.
static const uint kLightProbeBounces = 2;
static const float kLightProbeStillDistance = 1e-4;

struct LightProbe {
    float3 mOrigin;
    uint mPixel;     // x | y << 16
    float3 mDirection;
    uint mFrameIndex;
    float mLuminance;
    uint3 mPadding;
};

/** The light along a probe's path. isMoving: its first surface moves, which changes the light by itself and is
 *  for motion vectors to follow. */
float TraceLightProbe( DenoiserRayData data, LightProbe probe, out bool isMoving ) {
    uint2 pixel = uint2( probe.mPixel & 0xffffu, probe.mPixel >> 16 );
    gPathPixel = pixel;
    isMoving = false;

    PathSampler guideRandom = StartPathSampler( pixel, 0, kGuideSeedSalt );
    gFirstHit.mHasSurface = IntersectSurface( probe.mOrigin, probe.mDirection, RAY_MAX_DISTANCE, guideRandom, gFirstHit.mSurface, gFirstHit.mHit, false, false, true );
    gFirstHit.mIsKnown = true;

    if ( !gFirstHit.mHasSurface ) {
        return 0.0;
    }

    float3 position = gFirstHit.mSurface.mPosition;
    isMoving = any( abs( GetPreviousPosition( data, gFirstHit.mHit ) - position ) > kLightProbeStillDistance * max( gFirstHit.mHit.mDistance, 1.0 ) );

    PathSampler random = StartPathSampler( pixel, probe.mFrameIndex, kLightProbeSalt );
    SampledWavelengths lambda = RgbWavelengths();
    return GetLuminance( TracePath( probe.mOrigin, probe.mDirection, random, kLightProbeBounces, true, ( PreviousVertex )0, lambda ).xyz );
}

[shader( "compute" )]
[numthreads( kLightProbeGroupSize, kLightProbeGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    DenoiserRayData data = GetDenoiserRayData();
    uint2 blocks = ( data.mSize + kLightProbeBlock - 1 ) / kLightProbeBlock;

    if ( any( thread.xy >= blocks ) ) {
        return;
    }

    uint offset = ( thread.y * blocks.x + thread.x ) * sizeof( LightProbe );
    float2 change = 0.0;

    if ( data.mHasLightProbes != 0 ) {
        LightProbe last = LoadRWBufferValue<LightProbe>( data.mLightProbes, offset );
        bool isMoving;
        float luminance = TraceLightProbe( data, last, isMoving );
        change = float2( isMoving ? 0.0 : abs( luminance - last.mLuminance ), max( luminance, last.mLuminance ) );
    }

    RayImages[data.mMotionImages.z][thread.xy] = float4( change, 0.0, 0.0 );

    // The next one leaves from another pixel of the block, so that nothing is missed for long.
    uint2 dimensions = GetPathDimensions();
    uint scale = GetIndirectScale();
    uint choice = HashGridHash( thread.x + thread.y * 65536u ) + data.mFrameIndex * 7u;
    uint2 inner = uint2( choice % kLightProbeBlock, ( choice / kLightProbeBlock ) % kLightProbeBlock );
    uint2 pixel = min( ( thread.xy * kLightProbeBlock + inner ) * scale, dimensions - 1u );

    LightProbe probe = ( LightProbe )0;
    probe.mPixel = pixel.x | pixel.y << 16;
    probe.mFrameIndex = data.mFrameIndex;
    gPathPixel = pixel;
    GenerateCameraRay( pixel, kPixelCenter, probe.mOrigin, probe.mDirection );

    bool isMoving;
    probe.mLuminance = TraceLightProbe( data, probe, isMoving );
    StoreBufferValue( data.mLightProbes, offset, probe );
}
