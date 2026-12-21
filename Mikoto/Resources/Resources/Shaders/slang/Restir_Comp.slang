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

// ReSTIR for the path tracer's real-time mode, through RTXDI's resampling: the camera path's first
// surface draws its light from reservoirs reused over neighbours and frames instead of one sample.
//   ReSTIR DI ( Bitterli et al. 2020 ): direct light, in place of next-event estimation
//   ReSTIR GI ( Ouyang et al. 2021 ):   the first bounce's indirect light, in place of the path's
//                                       own continuation from it
// Either or both run ( RestirFrame::mFlags ), in two passes after the trace chosen by MKT_RESTIR_PASS:
//
//   candidates: DI streams light-tree candidates into a reservoir ( RIS ); GI takes the trace's own
//               bounce as its one candidate. Each is then reused temporally with last frame's final
//               reservoirs, found through the DLSS motion of the hit
//   shading:    spatial reuse among the resampled neighbours, stored as this frame's final
//               reservoir, then the exact BSDF and one shadow ray: f · Le · G · W for DI,
//               f · cos · L · W for GI, added to the noisy colour DLSS RR denoises
//
// The trace writes each pixel's surface and leaves out the light ReSTIR adds ( Restir_Surface.slang ).

#define MKT_PATH_COMPUTE 1
#define MKT_INLINE_RAY_QUERIES 1

#include "base/PathTracing_RayGeneration.slang"
#include "base/Restir_Passes.slang"

#define kRestirPassCandidates 0
#define kRestirPassShading 1

#ifndef MKT_RESTIR_PASS
#define MKT_RESTIR_PASS kRestirPassCandidates
#endif

// Random streams per pass.
static const uint kRestirCandidateSeed = 1;
static const uint kRestirTemporalSeed = 2;
static const uint kRestirSpatialSeed = 3;
static const uint kRestirGiTemporalSeed = 4;
static const uint kRestirGiSpatialSeed = 5;
static const uint kRestirShadowSalt = 0x52455354u;  // "REST"
static const uint kRestirGiShadowSalt = 0x52474931u;// "RGI1"

// Reuse settings, as RTXDI's sample defaults them: history up to 20 frames, four spatial
// neighbours ( eight where temporal reuse found nothing ) within 32 pixels, rejected beyond 10 %
// depth or 25° of normal.
static const uint kRestirMaxHistory = 20;
static const uint kRestirSpatialSamples = 4;
static const uint kRestirDisocclusionSamples = 8;
static const float kRestirSpatialRadius = 32.0;
static const float kRestirDepthThreshold = 0.1;
static const float kRestirNormalThreshold = 0.9;

// ---------------------------------------------------------------------------------------------
// ReSTIR DI: candidates
// ---------------------------------------------------------------------------------------------

// One candidate: a light from the light tree and a point on it, streamed with its target and the
// inverse of its density in the light's measure ( see Restir_Bridge ).
void StreamRestirCandidate( RAB_Surface surface, inout RTXDI_DIReservoir reservoir, inout RAB_LightSample selected, inout RTXDI_RandomSamplerState rng ) {
    float lightChoice = RTXDI_GetNextRandom( rng );
    float sampleChoice = RTXDI_GetNextRandom( rng );
    float2 u = float2( RTXDI_GetNextRandom( rng ), RTXDI_GetNextRandom( rng ) );
    SampledLight picked = SampleLight( RAB_GetSurfaceWorldPos( surface ), RAB_GetSurfaceNormal( surface ), lightChoice, true );

    if ( picked.mKind == kSampledLightNone || picked.mPmf <= 0.0 ) {
        return;
    }

    float2 uv = u;
    float density = picked.mPmf;

    if ( picked.mKind == kSampledLightEnvironment ) {
        float directionPdf;
        float3 direction = SampleSkyDirection( Parameters.mEnvironmentDistribution, sampleChoice, u, directionPdf );
        uv = EncodeRestirDirection( direction );
        density *= directionPdf;
    }
    else if ( picked.mKind == kSampledLightEmitter ) {
        EmitterRecord emitter = LoadEmitter( picked.mIndex );
        uv = SampleUniformTriangle( u ).yz;
        density *= emitter.mArea > 0.0 ? 1.0 / emitter.mArea : 0.0;
    }

    if ( density <= 0.0 ) {
        return;
    }

    RAB_LightInfo light = { picked.mKind, picked.mIndex };
    RAB_LightSample sample = RAB_SamplePolymorphicLight( light, surface, uv );
    float target = RAB_GetLightSampleTargetPdfForSurface( sample, surface );

    if ( RTXDI_StreamSample( reservoir, EncodeRestirLight( picked.mKind, picked.mIndex ), uv, RTXDI_GetNextRandom( rng ), target, 1.0 / density ) ) {
        selected = sample;
    }
}

RTXDI_DITemporalResamplingParameters GetRestirTemporalParameters() {
    RTXDI_DITemporalResamplingParameters parameters = ( RTXDI_DITemporalResamplingParameters )0;
    parameters.maxHistoryLength = kRestirMaxHistory;
    parameters.biasCorrectionMode = RTXDI_BIAS_CORRECTION_BASIC;
    parameters.depthThreshold = kRestirDepthThreshold;
    parameters.normalThreshold = kRestirNormalThreshold;
    return parameters;
}

void GenerateRestirCandidates( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    RTXDI_ReservoirBufferParameters reservoirs = GetRestirReservoirParameters( frame );
    RTXDI_DIReservoir reservoir = RTXDI_EmptyDIReservoir();

    if ( !RAB_IsSurfaceValid( surface ) ) {
        RTXDI_StoreDIReservoir( reservoir, reservoirs, pixel, kRestirResampledArray );
        return;
    }

    RTXDI_RandomSamplerState rng = RTXDI_InitRandomSampler( pixel, frame.mFrameIndex, kRestirCandidateSeed );
    RAB_LightSample selected = RAB_EmptyLightSample();
    uint candidates = max( frame.mLightCandidates, 1u );

    for ( uint candidate = 0; candidate < candidates; ++candidate ) {
        StreamRestirCandidate( surface, reservoir, selected, rng );
    }

    RTXDI_FinalizeResampling( reservoir, 1.0, float( candidates ) );
    reservoir.M = 1.0;

    if ( frame.mHistoryValid != 0 ) {
        RTXDI_RandomSamplerState temporalRng = RTXDI_InitRandomSampler( pixel, frame.mFrameIndex, kRestirTemporalSeed );
        int2 temporalPixel;
        reservoir = RTXDI_DITemporalResampling( pixel, surface, reservoir, temporalRng, GetRestirRuntimeParameters( frame ), reservoirs,
            GetRestirMotion( surface ), GetRestirFinalArray( frame, true ), GetRestirTemporalParameters(), temporalPixel, selected );
    }

    RTXDI_StoreDIReservoir( reservoir, reservoirs, pixel, kRestirResampledArray );
}

// ---------------------------------------------------------------------------------------------
// ReSTIR DI: shading
// ---------------------------------------------------------------------------------------------

RTXDI_DISpatialResamplingParameters GetRestirSpatialParameters() {
    RTXDI_DISpatialResamplingParameters parameters = ( RTXDI_DISpatialResamplingParameters )0;
    parameters.numSamples = kRestirSpatialSamples;
    parameters.numDisocclusionBoostSamples = kRestirDisocclusionSamples;
    parameters.samplingRadius = kRestirSpatialRadius;
    parameters.biasCorrectionMode = RTXDI_BIAS_CORRECTION_BASIC;
    parameters.depthThreshold = kRestirDepthThreshold;
    parameters.normalThreshold = kRestirNormalThreshold;
    parameters.targetHistoryLength = kRestirMaxHistory;
    parameters.enableMaterialSimilarityTest = 1;
    parameters.neighborOffsetSamplingMode = RTXDI_DI_NEIGHBOR_OFFSET_SAMPLING_MODE_LOW_DISCREPANCY;
    return parameters;
}

// f · Le · G · W with the exact surface and BSDF, through one shadow ray.
float3 ShadeRestirSample( uint2 pixel, RestirFrame frame, RAB_Surface surface, RTXDI_DIReservoir reservoir ) {
    RAB_LightInfo light = RAB_LoadLightInfo( RTXDI_GetDIReservoirLightIndex( reservoir ), false );
    RAB_LightSample sample = RAB_SamplePolymorphicLight( light, surface, RTXDI_GetDIReservoirSampleUV( reservoir ) );

    if ( sample.mGeometry <= 0.0 || !any( sample.mRadiance > 0.0 ) ) {
        return 0.0;
    }

    float3 view = surface.mRecord.mViewValid.xyz;
    Surface exact = EvaluateRestirSurface( surface );

    SampledWavelengths lambda = RgbWavelengths();
    float bsdfPdf;
    float3 reflected = EvaluateBSDF( exact, view, sample.mDirection, lambda, bsdfPdf ).xyz * GetScatteringCosine( exact, sample.mDirection );
    float3 contribution = reflected * sample.mRadiance * sample.mGeometry * RTXDI_GetDIReservoirInvPdf( reservoir );

    if ( !any( contribution > 0.0 ) ) {
        return 0.0;
    }

    float3 direction = sample.mDirection;
    float maximum = RAY_MAX_DISTANCE;

    if ( !sample.mIsInfinite && !GetShadowSegment( exact, sample.mPosition, direction, maximum ) ) {
        return 0.0;
    }

    PathSampler random = StartPathSampler( pixel, frame.mFrameIndex, kRestirShadowSalt );
    return contribution * ShadowTransmittance( exact, direction, maximum, LoadCameraMedia(), random, lambda ).xyz;
}

void ShadeRestir( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    RTXDI_ReservoirBufferParameters reservoirs = GetRestirReservoirParameters( frame );
    RTXDI_DIReservoir reservoir = RTXDI_EmptyDIReservoir();

    if ( RAB_IsSurfaceValid( surface ) ) {
        RTXDI_DIReservoir resampled = RTXDI_LoadDIReservoir( reservoirs, pixel, kRestirResampledArray );
        RTXDI_RandomSamplerState rng = RTXDI_InitRandomSampler( pixel, frame.mFrameIndex, kRestirSpatialSeed );
        RAB_LightSample selected = RAB_EmptyLightSample();
        reservoir = RTXDI_DISpatialResampling( pixel, surface, resampled, rng, GetRestirRuntimeParameters( frame ), reservoirs,
            kRestirResampledArray, GetRestirSpatialParameters(), selected );
    }

    RTXDI_StoreDIReservoir( reservoir, reservoirs, pixel, GetRestirFinalArray( frame, false ) );

    if ( RTXDI_IsValidDIReservoir( reservoir ) ) {
        AddRestirLight( pixel, frame, ShadeRestirSample( pixel, frame, surface, reservoir ) );
    }
}

// ---------------------------------------------------------------------------------------------
// ReSTIR GI
// ---------------------------------------------------------------------------------------------

// Reuse settings, as RTXDI's sample defaults them: history up to 8 frames, a sample retired after
// 30, two spatial neighbours ( within the DI radius ), rejected beyond 10 % depth or a normal
// cosine below 0.6.
static const uint kRestirGiMaxHistory = 8;
static const uint kRestirGiMaxAge = 30;
static const uint kRestirGiSpatialSamples = 2;
static const float kRestirGiNormalThreshold = 0.6;

// The trace's own bounce: one candidate, its weight the inverse of the BSDF's solid-angle density.
RTXDI_GIReservoir LoadRestirGiCandidate( uint2 pixel, RestirFrame frame ) {
    RestirGiSample sample = LoadBufferValue<RestirGiSample>( frame.mGiSamples, GetRestirSurfaceIndex( frame, pixel ) * sizeof( RestirGiSample ) );

    if ( sample.mPositionPdf.w <= 0.0 ) {
        return RTXDI_EmptyGIReservoir();
    }

    return RTXDI_MakeGIReservoir( sample.mPositionPdf.xyz, sample.mNormal.xyz, sample.mRadiance.rgb, sample.mPositionPdf.w );
}

RTXDI_GITemporalResamplingParameters GetRestirGiTemporalParameters() {
    RTXDI_GITemporalResamplingParameters parameters = ( RTXDI_GITemporalResamplingParameters )0;
    parameters.depthThreshold = kRestirDepthThreshold;
    parameters.normalThreshold = kRestirGiNormalThreshold;
    parameters.maxHistoryLength = kRestirGiMaxHistory;
    parameters.enableFallbackSampling = 1;
    parameters.biasCorrectionMode = RTXDI_BIAS_CORRECTION_BASIC;
    parameters.maxReservoirAge = kRestirGiMaxAge;
    return parameters;
}

RTXDI_GISpatialResamplingParameters GetRestirGiSpatialParameters() {
    RTXDI_GISpatialResamplingParameters parameters = ( RTXDI_GISpatialResamplingParameters )0;
    parameters.depthThreshold = kRestirDepthThreshold;
    parameters.normalThreshold = kRestirGiNormalThreshold;
    parameters.numSamples = kRestirGiSpatialSamples;
    parameters.samplingRadius = kRestirSpatialRadius;
    parameters.biasCorrectionMode = RTXDI_BIAS_CORRECTION_BASIC;
    return parameters;
}

void ResampleRestirGiTemporally( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    RTXDI_ReservoirBufferParameters reservoirs = GetRestirReservoirParameters( frame );
    RTXDI_GIReservoir reservoir = RTXDI_EmptyGIReservoir();

    if ( RAB_IsSurfaceValid( surface ) ) {
        reservoir = LoadRestirGiCandidate( pixel, frame );

        if ( frame.mHistoryValid != 0 ) {
            RTXDI_RandomSamplerState rng = RTXDI_InitRandomSampler( pixel, frame.mFrameIndex, kRestirGiTemporalSeed );
            reservoir = RTXDI_GITemporalResampling( pixel, surface, GetRestirMotion( surface ), GetRestirFinalArray( frame, true ), reservoir, rng,
                GetRestirRuntimeParameters( frame ), reservoirs, GetRestirGiTemporalParameters() );
        }
    }

    RTXDI_StoreGIReservoir( reservoir, reservoirs, pixel, kRestirResampledArray );
}

// f · cos · L · W towards the reservoir's point, with the exact surface and BSDF, through one shadow
// ray: a neighbour's point may be hidden from this surface. A sky sample stands at
// kRestirSkyDistance and is tested along its direction to the scene's end.
float3 ShadeRestirGiSample( uint2 pixel, RestirFrame frame, RAB_Surface surface, RTXDI_GIReservoir reservoir ) {
    float3 view = surface.mRecord.mViewValid.xyz;
    Surface exact = EvaluateRestirSurface( surface );
    float3 toSample = reservoir.position - exact.mPosition;
    float distance = length( toSample );

    if ( distance <= 0.0 ) {
        return 0.0;
    }

    float3 direction = toSample / distance;
    SampledWavelengths lambda = RgbWavelengths();
    float bsdfPdf;
    float3 reflected = EvaluateBSDF( exact, view, direction, lambda, bsdfPdf ).xyz * GetScatteringCosine( exact, direction );
    float3 contribution = reflected * reservoir.radiance * reservoir.weightSum;

    if ( !any( contribution > 0.0 ) ) {
        return 0.0;
    }

    float maximum = RAY_MAX_DISTANCE;
    bool isSky = distance >= kRestirSkyDistance * 0.5;

    if ( !isSky && !GetShadowSegment( exact, reservoir.position, direction, maximum ) ) {
        return 0.0;
    }

    PathSampler random = StartPathSampler( pixel, frame.mFrameIndex, kRestirGiShadowSalt );
    return contribution * ShadowTransmittance( exact, direction, maximum, LoadCameraMedia(), random, lambda ).xyz;
}

void ShadeRestirGi( uint2 pixel, RestirFrame frame, RAB_Surface surface ) {
    RTXDI_ReservoirBufferParameters reservoirs = GetRestirReservoirParameters( frame );
    RTXDI_GIReservoir reservoir = RTXDI_EmptyGIReservoir();

    if ( RAB_IsSurfaceValid( surface ) ) {
        RTXDI_GIReservoir resampled = RTXDI_LoadGIReservoir( reservoirs, pixel, kRestirResampledArray );
        RTXDI_RandomSamplerState rng = RTXDI_InitRandomSampler( pixel, frame.mFrameIndex, kRestirGiSpatialSeed );
        reservoir = RTXDI_GISpatialResampling( pixel, surface, kRestirResampledArray, resampled, rng, GetRestirRuntimeParameters( frame ), reservoirs,
            GetRestirGiSpatialParameters() );
    }

    RTXDI_StoreGIReservoir( reservoir, reservoirs, pixel, GetRestirFinalArray( frame, false ) );

    if ( RTXDI_IsValidGIReservoir( reservoir ) ) {
        AddRestirLight( pixel, frame, ShadeRestirGiSample( pixel, frame, surface, reservoir ) );
    }
}

[shader( "compute" )]
[numthreads( kRestirGroupSize, kRestirGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    RestirFrame frame = LoadRestirFrame();

    if ( any( thread.xy >= frame.mDimensions ) ) {
        return;
    }

    gPathPixel = thread.xy;
    gRestirReservoirs = RWBufferReference<RTXDI_PackedDIReservoir>( frame.mReservoirs );
    gRestirGiReservoirs = RWBufferReference<RTXDI_PackedGIReservoir>( frame.mGiReservoirs );
    RAB_Surface surface = RAB_GetGBufferSurface( int2( thread.xy ), false );

#if MKT_RESTIR_PASS == kRestirPassCandidates
    if ( ( frame.mFlags & kRestirDirect ) != 0 ) {
        GenerateRestirCandidates( thread.xy, frame, surface );
    }

    if ( ( frame.mFlags & kRestirIndirect ) != 0 ) {
        ResampleRestirGiTemporally( thread.xy, frame, surface );
    }
#else
    if ( ( frame.mFlags & kRestirDirect ) != 0 ) {
        ShadeRestir( thread.xy, frame, surface );
    }

    if ( ( frame.mFlags & kRestirIndirect ) != 0 ) {
        ShadeRestirGi( thread.xy, frame, surface );
    }
#endif
}
