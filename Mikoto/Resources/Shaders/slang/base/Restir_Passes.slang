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

// What the ReSTIR passes ( Restir_Comp.slang, RestirPT_Comp.slang ) share: RTXDI's reservoir
// layout and runtime parameters, the reservoir arrays, the motion of a pixel's hit, and how
// resampled light joins the denoisers' noisy picture.

#pragma once

#include "PathTracing_DenoiserOutput.slang"
#include "Restir_Bridge.slang"

static const uint kRestirGroupSize = 8;

// Reservoir arrays: the final reservoirs alternate by frame ( 0, 1 ), so temporal reuse reads last
// frame's; the candidates after temporal reuse wait in the third.
static const uint kRestirResampledArray = 2;

// Neighbour offsets cycle through this many points of the R2 sequence ( Restir_Bridge ).
static const uint kRestirNeighborOffsetCount = 8192;

RTXDI_ReservoirBufferParameters GetRestirReservoirParameters( RestirFrame frame ) {
    uint2 blocks = ( frame.mDimensions + RTXDI_RESERVOIR_BLOCK_SIZE - 1 ) / RTXDI_RESERVOIR_BLOCK_SIZE;
    RTXDI_ReservoirBufferParameters parameters = ( RTXDI_ReservoirBufferParameters )0;
    parameters.reservoirBlockRowPitch = blocks.x * RTXDI_RESERVOIR_BLOCK_SIZE * RTXDI_RESERVOIR_BLOCK_SIZE;
    parameters.reservoirArrayPitch = parameters.reservoirBlockRowPitch * blocks.y;
    return parameters;
}

RTXDI_RuntimeParameters GetRestirRuntimeParameters( RestirFrame frame ) {
    RTXDI_RuntimeParameters parameters = ( RTXDI_RuntimeParameters )0;
    parameters.neighborOffsetMask = kRestirNeighborOffsetCount - 1u;
    parameters.frameIndex = frame.mFrameIndex;
    return parameters;
}

uint GetRestirFinalArray( RestirFrame frame, bool previousFrame ) {
    return ( frame.mFrameIndex + ( previousFrame ? 1u : 0u ) ) & 1u;
}

// Where the hit was last frame, as the guides' motion has it.
float3 GetRestirMotion( RAB_Surface surface ) {
    DenoiserRayData data = GetDenoiserRayData();
    Hit hit = ( Hit )0;
    hit.mInstance = surface.mRecord.mHit.x;
    hit.mTriangle = surface.mRecord.mHit.y;
    hit.mBarycentrics = asfloat( surface.mRecord.mHit.zw );
    float3 position = RAB_GetSurfaceWorldPos( surface );
    return float3( GetGuideMotion( data, float4( position, 1.0 ), float4( GetPreviousPosition( data, hit ), 1.0 ) ).xy, 0.0 );
}

// Light resampled at a surface, and how much of it the surface scattered diffusely.
struct RestirLight {
    float3 mLight;
    float3 mDiffuse;
};

RestirLight MakeRestirLight( float3 light, float3 diffuseShare ) {
    RestirLight result;
    result.mLight = light;
    result.mDiffuse = light * diffuseShare;
    return result;
}

// Resampled light reaches the picture once per pixel, while the picture averages the frame's samples.
void AddRestirLight( uint2 pixel, RestirFrame frame, RestirLight light ) {
    float weight = 1.0 / float( max( frame.mSamples, 1u ) );
    RayImages[frame.mColorImage][pixel] += float4( light.mLight * weight, 0.0 );

    if ( frame.mDiffuseImage != 0 ) {
        RayImages[frame.mDiffuseImage][pixel] += float4( light.mDiffuse * weight, 0.0 );
        RayImages[frame.mSpecularImage][pixel] += float4( ( light.mLight - light.mDiffuse ) * weight, 0.0 );
    }
}
