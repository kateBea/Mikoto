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
// layout and runtime parameters, the reservoir arrays, the DLSS motion of a pixel's hit, and how
// resampled light joins DLSS RR's noisy colour.

#pragma once

#include "PathTracing_DlssOutput.slang"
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

// Where the hit was last frame, from the same previous positions DLSS RR's motion uses.
float3 GetRestirMotion( RAB_Surface surface ) {
    DlssRayData dlss = LoadBufferValue<DlssRayData>( Parameters.mReconstruction, 0 );
    Hit hit = ( Hit )0;
    hit.mInstance = surface.mRecord.mHit.x;
    hit.mTriangle = surface.mRecord.mHit.y;
    hit.mBarycentrics = asfloat( surface.mRecord.mHit.zw );
    float3 position = RAB_GetSurfaceWorldPos( surface );
    return float3( GetDlssMotion( dlss, float4( position, 1.0 ), float4( GetDlssPreviousPosition( dlss, hit ), 1.0 ) ), 0.0 );
}

// Resampled light reaches the colour once per pixel, while the colour averages the frame's samples.
void AddRestirLight( uint2 pixel, RestirFrame frame, float3 light ) {
    RayImages[frame.mColorImage][pixel] += float4( light / float( max( frame.mSamples, 1u ) ), 0.0 );
}
