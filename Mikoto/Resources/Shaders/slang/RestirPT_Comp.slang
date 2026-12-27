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
// neighbours and frames. Five passes after the trace, chosen by MKT_RESTIR_PT_PASS:
//
//   initial:  one path per pixel from its first surface
//   temporal: combined with last frame's final reservoir at the motion of the hit
//   shift:    each pixel's path moved to its partner's surface
//   spatial:  combined with the partner's, stored as this frame's final reservoir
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
#define kRestirPtPassShift 2
#define kRestirPtPassSpatial 3
#define kRestirPtPassShading 4

#ifndef MKT_RESTIR_PT_PASS
#define MKT_RESTIR_PT_PASS kRestirPtPassInitial
#endif

// Random streams per pass.
static const uint kRestirPtInitialSeed = 21;
static const uint kRestirPtReplaySeed = 22;
static const uint kRestirPtTemporalSeed = 23;
static const uint kRestirPtSpatialSeed = 24;
static const uint kRestirPtPartnerSeed = 25;
static const uint kRestirPtCopySeed = 26;

// Reuse, after RTXDI's defaults with DLSS RR: history up to 20 frames, one neighbour within 32
// pixels, rejected beyond 10 % depth or a normal cosine below 0.6, or on an unlike material.
static const float kRestirPtMaxHistory = 20.0;
static const uint kRestirPtPartnerBits = 5;// partners stand in the same square of 32 pixels
static const float kRestirPtDepthThreshold = 0.1;
static const float kRestirPtNormalThreshold = 0.6;

// Where many pixels around hold copies of the same path, history counts for less, or the copies would stay for
// long and show as blotches.
static const uint kRestirPtCopySamples = 16;
static const float kRestirPtCopyRadius = 16.0;
static const float kRestirPtCopyWeight = 1.0;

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

bool ArePartners( RAB_Surface first, RAB_Surface second ) {
    return RAB_IsSurfaceValid( first ) && IsRestirPtNeighbor( first, second ) && IsRestirPtNeighbor( second, first );
}

/** The pixel this one exchanges paths with, which has this one as its partner: flipping the same bits twice leads back.
 *  The squares move in each frame, and each flips bits of its own. */
bool GetRestirPtPartner( uint2 pixel, RestirFrame frame, out uint2 partner ) {
    static const uint kSquare = 1u << kRestirPtPartnerBits;
    RTXDI_RandomSamplerState grid = RTXDI_InitRandomSampler( uint2( 0 ), frame.mFrameIndex, kRestirPtPartnerSeed );
    uint2 offset = uint2( RTXDI_GetNextRandom( grid ) * kSquare, RTXDI_GetNextRandom( grid ) * kSquare );
    uint2 place = pixel + offset;

    RTXDI_RandomSamplerState square = RTXDI_InitRandomSampler( ( place >> kRestirPtPartnerBits ) + 1, frame.mFrameIndex, kRestirPtPartnerSeed );
    uint bits = 1 + min( uint( RTXDI_GetNextRandom( square ) * ( kSquare * kSquare - 1 ) ), kSquare * kSquare - 2 );
    int2 found = int2( place ^ uint2( bits & ( kSquare - 1 ), bits >> kRestirPtPartnerBits ) ) - int2( offset );
    partner = uint2( found );
    return all( found >= 0 ) && all( found < int2( frame.mDimensions ) );
}

/** How much history counts at a pixel of the last frame: less, the more of those around it hold the same path. */
float GetRestirPtHistory( RestirFrame frame, uint2 pixel, uint seed, inout RTXDI_RandomSamplerState rng ) {
    uint first = uint( RTXDI_GetNextRandom( rng ) * float( kRestirNeighborOffsetCount ) );
    uint copies = 0;

    for ( uint index = 0; index < kRestirPtCopySamples; ++index ) {
        int2 place = int2( pixel ) + int2( round( gRestirNeighborOffsets[( first + index ) % kRestirNeighborOffsetCount] * kRestirPtCopyRadius ) );

        if ( all( place >= 0 ) && all( place < int2( frame.mDimensions ) ) && any( place != int2( pixel ) ) ) {
            copies += LoadRestirPtReservoir( frame, uint2( place ), GetRestirFinalArray( frame, true ) ).mSeed == seed ? 1 : 0;
        }
    }

    return max( kRestirPtMaxHistory / ( 1.0 + kRestirPtCopyWeight * float( copies ) ), 1.0 );
}

void GenerateRestirPtPaths( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    RestirPtReservoir reservoir = ( RestirPtReservoir )0;

    // A pixel without a path in this frame lives on reused ones.
    if ( RAB_IsSurfaceValid( surface ) && surface.mRecord.mDiffuse.w == 0.0 ) {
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

    if ( !IsRestirPtValid( history ) ) {
        return;
    }

    RestirPtShift toHistory = IsRestirPtValid( canonical ) ? ShiftRestirPtPath( canonical, previousSurface ) : ( RestirPtShift )0;
    RestirPtShift toCanonical = ShiftRestirPtPath( history, surface );
    float mostHistory = GetRestirPtHistory( frame, previous, history.mSeed, rng );
    StoreRestirPtReservoir( frame, pixel, kRestirResampledArray,
        CombineRestirPtReservoirs( canonical, toHistory, history, toCanonical, mostHistory, rng ) );
}

RestirPtShift LoadRestirPtShift( RestirFrame frame, uint2 pixel ) {
    return LoadRWBufferValue<RestirPtShift>( frame.mPtShifts, GetRestirPtIndex( frame, pixel, 0 ) * sizeof( RestirPtShift ) );
}

void ShiftRestirPtToPartner( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    RestirPtShift shift = ( RestirPtShift )0;
    RestirPtReservoir reservoir = LoadRestirPtReservoir( frame, pixel, kRestirResampledArray );
    uint2 partner;

    if ( RAB_IsSurfaceValid( surface ) && IsRestirPtValid( reservoir ) && GetRestirPtPartner( pixel, frame, partner ) ) {
        RAB_Surface partnerSurface = RAB_GetGBufferSurface( int2( partner ), false );

        if ( ArePartners( surface, partnerSurface ) ) {
            shift = ShiftRestirPtPath( reservoir, partnerSurface );
        }
    }

    StoreBufferValue( frame.mPtShifts, GetRestirPtIndex( frame, pixel, 0 ) * sizeof( RestirPtShift ), shift );
}

void ResampleRestirPtSpatially( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    RestirPtReservoir reservoir = ( RestirPtReservoir )0;

    if ( RAB_IsSurfaceValid( surface ) ) {
        reservoir = LoadRestirPtReservoir( frame, pixel, kRestirResampledArray );
        uint2 partner;

        if ( GetRestirPtPartner( pixel, frame, partner ) && ArePartners( surface, RAB_GetGBufferSurface( int2( partner ), false ) ) ) {
            RTXDI_RandomSamplerState rng = RTXDI_InitRandomSampler( pixel, frame.mFrameIndex, kRestirPtSpatialSeed );
            RestirPtReservoir other = LoadRestirPtReservoir( frame, partner, kRestirResampledArray );
            reservoir = CombineRestirPtReservoirs( reservoir, LoadRestirPtShift( frame, pixel ), other, LoadRestirPtShift( frame, partner ), kRestirPtMaxHistory, rng );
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
#elif MKT_RESTIR_PT_PASS == kRestirPtPassShift
    ShiftRestirPtToPartner( thread.xy, frame, surface );
#elif MKT_RESTIR_PT_PASS == kRestirPtPassSpatial
    ResampleRestirPtSpatially( thread.xy, frame, surface );
#else
    ShadeRestirPtPaths( thread.xy, frame, surface );
#endif
}
