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

// ReSTIR PT for the path tracer's real-time mode ( base/Restir_PathTracer.slang ): all the light the
// denoisers' frame's first surface gathers after its first bounce comes from whole paths reused over
// neighbours and frames. Four passes after the trace, chosen by MKT_RESTIR_PT_PASS:
//
//   initial:  one path per pixel from its first surface
//   temporal: combined with last frame's final reservoir at the motion of the hit
//   spatial:  combined with one neighbour's, stored as this frame's final reservoir
//   shading:  W · p̂ added to the noisy picture that gets denoised
//
// The trace leaves out everything after the first surface's bounce ( Restir_Surface, kRestirPath ).

#define MKT_PATH_COMPUTE 1
#define MKT_INLINE_RAY_QUERIES 1

#include "base/PathTracing_RayGeneration.slang"
#include "base/Restir_Passes.slang"
#include "base/Restir_PathTracer.slang"

#define kRestirPtPassInitial 0
#define kRestirPtPassTemporal 1
#define kRestirPtPassSpatial 2
#define kRestirPtPassShading 3

#ifndef MKT_RESTIR_PT_PASS
#define MKT_RESTIR_PT_PASS kRestirPtPassInitial
#endif

// Random streams per pass.
static const uint kRestirPtInitialSeed = 21;
static const uint kRestirPtReplaySeed = 22;
static const uint kRestirPtTemporalSeed = 23;
static const uint kRestirPtSpatialSeed = 24;

// Reuse, after RTXDI's defaults with DLSS RR: history up to 20 frames, one neighbour within 32
// pixels, rejected beyond 10 % depth or a normal cosine below 0.6, or on an unlike material.
static const float kRestirPtMaxHistory = 20.0;
static const float kRestirPtSpatialRadius = 32.0;
static const float kRestirPtDepthThreshold = 0.1;
static const float kRestirPtNormalThreshold = 0.6;

uint GetRestirPtIndex( RestirFrame frame, uint2 pixel, uint array ) {
    return ( array * frame.mDimensions.y + pixel.y ) * frame.mDimensions.x + pixel.x;
}

RestirPtReservoir LoadRestirPtReservoir( RestirFrame frame, uint2 pixel, uint array ) {
    return LoadRWBufferValue<RestirPtReservoir>( frame.mPtReservoirs, GetRestirPtIndex( frame, pixel, array ) * sizeof( RestirPtReservoir ) );
}

void StoreRestirPtReservoir( RestirFrame frame, uint2 pixel, uint array, RestirPtReservoir reservoir ) {
    StoreBufferValue( frame.mPtReservoirs, GetRestirPtIndex( frame, pixel, array ) * sizeof( RestirPtReservoir ), reservoir );
}

// Whether another pixel's surface is alike enough to reuse its path.
bool IsRestirPtNeighbor( RAB_Surface surface, RAB_Surface neighbor ) {
    if ( !RAB_IsSurfaceValid( neighbor ) ) {
        return false;
    }

    float depth = RAB_GetSurfaceLinearDepth( surface );
    return dot( RAB_GetSurfaceNormal( surface ), RAB_GetSurfaceNormal( neighbor ) ) >= kRestirPtNormalThreshold &&
           abs( RAB_GetSurfaceLinearDepth( neighbor ) - depth ) <= kRestirPtDepthThreshold * depth &&
           RAB_AreMaterialsSimilar( RAB_GetMaterial( surface ), RAB_GetMaterial( neighbor ) );
}

void GenerateRestirPtPaths( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    RestirPtReservoir reservoir = ( RestirPtReservoir )0;

    if ( RAB_IsSurfaceValid( surface ) ) {
        RTXDI_RandomSamplerState rng = RTXDI_InitRandomSampler( pixel, frame.mFrameIndex, kRestirPtInitialSeed );
        RTXDI_RandomSamplerState replay = RTXDI_InitRandomSampler( pixel, frame.mFrameIndex, kRestirPtReplaySeed );
        uint seed = RTXDI_murmur3( replay );
        reservoir = GenerateRestirPtPath( surface, seed, rng );
    }

    StoreRestirPtReservoir( frame, pixel, kRestirResampledArray, reservoir );
}

void ResampleRestirPtTemporally( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    if ( frame.mHistoryValid == 0 || !RAB_IsSurfaceValid( surface ) ) {
        return;
    }

    float2 previousPixel = float2( pixel ) + 0.5 + GetRestirMotion( surface ).xy;

    if ( any( previousPixel < 0.0 ) || any( previousPixel >= float2( frame.mDimensions ) ) ) {
        return;
    }

    uint2 previous = uint2( previousPixel );
    RAB_Surface previousSurface = RAB_GetGBufferSurface( int2( previous ), true );

    if ( !IsRestirPtNeighbor( surface, previousSurface ) ) {
        return;
    }

    RTXDI_RandomSamplerState rng = RTXDI_InitRandomSampler( pixel, frame.mFrameIndex, kRestirPtTemporalSeed );
    RestirPtReservoir canonical = LoadRestirPtReservoir( frame, pixel, kRestirResampledArray );
    RestirPtReservoir history = LoadRestirPtReservoir( frame, previous, GetRestirFinalArray( frame, true ) );
    RestirPtReservoir combined = CombineRestirPtReservoirs( canonical, surface, history, previousSurface, kRestirPtMaxHistory, rng );
    StoreRestirPtReservoir( frame, pixel, kRestirResampledArray, combined );
}

void ResampleRestirPtSpatially( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    RestirPtReservoir reservoir = ( RestirPtReservoir )0;

    if ( RAB_IsSurfaceValid( surface ) ) {
        RTXDI_RandomSamplerState rng = RTXDI_InitRandomSampler( pixel, frame.mFrameIndex, kRestirPtSpatialSeed );
        reservoir = LoadRestirPtReservoir( frame, pixel, kRestirResampledArray );

        uint offsetIndex = uint( RTXDI_GetNextRandom( rng ) * float( kRestirNeighborOffsetCount ) );
        int2 neighbor = int2( pixel ) + int2( round( gRestirNeighborOffsets[offsetIndex] * kRestirPtSpatialRadius ) );

        if ( all( neighbor >= 0 ) && all( neighbor < int2( frame.mDimensions ) ) && any( neighbor != int2( pixel ) ) ) {
            RAB_Surface neighborSurface = RAB_GetGBufferSurface( neighbor, false );

            if ( IsRestirPtNeighbor( surface, neighborSurface ) ) {
                RestirPtReservoir other = LoadRestirPtReservoir( frame, uint2( neighbor ), kRestirResampledArray );
                reservoir = CombineRestirPtReservoirs( reservoir, surface, other, neighborSurface, kRestirPtMaxHistory, rng );
            }
        }
    }

    StoreRestirPtReservoir( frame, pixel, GetRestirFinalArray( frame, false ), reservoir );
}

// W · p̂: the target holds the whole path's light at this pixel's first surface.
void ShadeRestirPtPaths( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    if ( !RAB_IsSurfaceValid( surface ) ) {
        return;
    }

    RestirPtReservoir reservoir = LoadRestirPtReservoir( frame, pixel, GetRestirFinalArray( frame, false ) );

    if ( !IsRestirPtValid( reservoir ) ) {
        return;
    }

    float3 light = reservoir.mWeight * reservoir.mTarget;
    light = select( isfinite( light ) && light > 0.0, light, 0.0 );

    // The reservoir keeps the path's light, not its direction: the surface's colors tell the parts apart.
    float3 diffuse = surface.mRecord.mDiffuse.rgb;
    float3 reflected = diffuse + surface.mRecord.mSpecular.rgb;
    AddRestirLight( pixel, frame, MakeRestirLight( light, diffuse / max( reflected, 1e-4 ) ) );
}

[shader( "compute" )]
[numthreads( kRestirGroupSize, kRestirGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    RestirFrame frame = LoadRestirFrame();

    if ( any( thread.xy >= frame.mDimensions ) ) {
        return;
    }

    gPathPixel = thread.xy;
    RAB_Surface surface = RAB_GetGBufferSurface( int2( thread.xy ), false );

#if MKT_RESTIR_PT_PASS == kRestirPtPassInitial
    GenerateRestirPtPaths( thread.xy, frame, surface );
#elif MKT_RESTIR_PT_PASS == kRestirPtPassTemporal
    ResampleRestirPtTemporally( thread.xy, frame, surface );
#elif MKT_RESTIR_PT_PASS == kRestirPtPassSpatial
    ResampleRestirPtSpatially( thread.xy, frame, surface );
#else
    ShadeRestirPtPaths( thread.xy, frame, surface );
#endif
}
