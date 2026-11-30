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

// Dispatch the requested path-traced or hybrid lighting mode for each camera pixel. History
// handling and NRD signal generation branch here before tracing work is submitted.

#ifndef MKT_NRD_TRACE
#define MKT_NRD_TRACE 0
#endif

#include "base/HeightMapping_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/RayTracing_Bindings.slang"
#include "PathTracing_Common.slang"

// Keep transport helpers eligible for inlining. Large out-parameter records
// made the forced-noinline path measurably slower on the GPU.
// https://developer.nvidia.com/blog/best-practices-for-using-nvidia-rtx-ray-tracing-updated/
#include "base/PathTracing_AmbientOcclusion.slang"
#include "base/PathTracing_Bsdf.slang"
#include "base/PathTracing_Camera.slang"
#include "base/PathTracing_Environment.slang"
#include "base/PathTracing_Integrator.slang"
#include "base/PathTracing_Lights.slang"
#include "base/PathTracing_Media.slang"
#include "base/PathTracing_Sampling.slang"
#include "base/PathTracing_Surface.slang"

// Transport and sampling are adapted from PBRT v4, in RGB for Mikoto's glTF materials.
// PBRT-derived portions: Copyright (c) 1998-2020 Matt Pharr, Wenzel Jakob, Greg Humphreys.
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/cpu/integrators.cpp

// Use the frame graph's shared SRV, UAV and sampler bindings.
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> )
RayTextures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> )
RayImages;
MKT_DECLARE_SAMPLERS RaySamplers;

// Different rays in a wave can hit different materials.
Texture2D<float4> MaterialMap( uint index ) {
    return RayTextures[NonUniformResourceIndex( index )];
}

SamplerState MaterialSampler() {
    return RaySamplers[Parameters.mMaterialSampler];
}

Texture2D<float4> AtmosphereMap( uint index ) {
    return RayTextures[NonUniformResourceIndex( Parameters.mAtmosphereTextures[index] )];
}

SamplerState GetAtmosphereSampler() {
    return RaySamplers[Parameters.mAtmosphereSampler];
}

#define MKT_ATMOSPHERE_RAY_TRACING
#include "Atmosphere_Common.slang"

struct ViewEffectsRecord {
    AtmosphereData mAtmosphere;
    float4 mControl;
    float4 mBackground;
    float4 mLensRight;
    float4 mLensUp;
    float4 mLensForward;
};

ViewEffectsRecord Effects() {
    return LoadBufferValue<ViewEffectsRecord>( Parameters.mViewEffects, 0 );
}

uint PixelSampleSeed( uint2 pixel, uint sample ) {
    // Reserve disjoint sample blocks even when samples per frame changes.
    // Camera edits clear accumulation while this independent stream continues.
    // https://pbr-book.org/4ed/Sampling_and_Reconstruction/Independent_Sampler
    uint sampleIndex = Parameters.mFrame.x * SAMPLE_STREAMS_PER_FRAME + sample;
    return ( pixel.x + pixel.y * DispatchRaysDimensions().x + 1u ) ^ ( sampleIndex * SAMPLE_SEED_STRIDE );
}

// Options.y carries the enabled hybrid shadow sample count (zero disables it).
// Average the full direct-light estimator so finite emitter sampling retains
// its original energy as the sample budget increases. Each light's visibility
// ray follows the same sampled sun direction or sphere point as its BSDF query.
float3 HybridDirect( Surface surface, float3 toEye, inout uint random ) {
    uint samples = min( Parameters.mOptions.y, kMaxHybridShadowSamplesPerFrame );
    float3 radiance = 0;
    for ( uint sample = 0; sample < samples; ++sample ) {
        radiance += Direct( surface, toEye, random, true );
    }
    return radiance / float( max( samples, 1u ) );
}

float4 ResolveHybridDirectHistory( uint2 pixel, float3 direct, bool receiver ) {
    uint samples = min( Parameters.mOptions.y, kMaxHybridShadowSamplesPerFrame );
    if ( !receiver || samples == 0 ) {
        return float4( 0 );
    }

    // Ray generation has exactly one invocation per output texel. It can read
    // its previous direct-light average before overwriting that same texel;
    // the graph's storage read/write dependency orders successive submissions.
    // Alpha stores the direct sample count, never the indirect/NRD sample count.
    float4 history = float4( 0 );
    if ( ( Parameters.mOptions.z & kHybridShadowHistoryOption ) != 0 ) {
        history = RayImages[Parameters.mOutput][pixel];
    }
    float previousSamples = min( history.a, float( kHybridShadowHistoryLimit - samples ) );
    float totalSamples = previousSamples + float( samples );
    // At the cap, retain a bounded moving average so new samples still reduce
    // noise. Any camera, scene or light edit clears the CPU validity flag;
    // un-reprojected samples must never trail a moving receiver or camera.
    return float4( ( history.rgb * previousSamples + direct * float( samples ) ) / totalSamples, totalSamples );
}

// Camera paths and both hybrid lobes enter transport at ONE call site.
// Inlining separate path/GI/reflection entry functions cloned the complete
// material/volume/subsurface integrator three times. With sheen and per-map UV
// transforms the ordinary ray program grew enough that Vulkan pipeline creation
// failed, even before project selection. A dynamic lobe loop keeps the shader
// compact without forcing large Surface records through noinline call frames.
// Sampling order and the first-bounce PDF/throughput remain the same as Indirect.
void RenderRawLighting( uint2 pixel ) {
    bool cameraPath = Parameters.mFrame.w != 0;
    bool gi = ( Parameters.mOptions.z & kHybridGiOption ) != 0;
    bool reflections = ( Parameters.mOptions.z & kHybridReflectionsOption ) != 0;
    uint previousSamples = Parameters.mOptions.x;
    uint sampleCap = Parameters.mOptions.w;
    uint samples = cameraPath ? min( Parameters.mFrame.y, sampleCap - min( previousSamples, sampleCap ) ) : Parameters.mFrame.y;

    uint random = PixelSampleSeed( pixel, 0 );
    float3 cameraOrigin;
    float3 cameraDirection;
    GenerateCameraRay( pixel, float2( 0.5 ), cameraOrigin, cameraDirection );
    Surface surface = ( Surface )0;
    Hit hit;
    bool found = false;
    float3 direct = float3( 0 );
    if ( !cameraPath ) {
        // Hybrid raster consumers need the nearest opaque receiver once per
        // pixel. Camera paths perform their own jittered primary intersection.
        found = Intersect( cameraOrigin, cameraDirection, RAY_MAX_DISTANCE, random, surface, hit, true );
        if ( found && Parameters.mOptions.y != 0 ) {
            direct = HybridDirect( surface, -cameraDirection, random );
        }
    }

    float3 sum = float3( 0 );
    for ( uint sample = 0; sample < samples; ++sample ) {
        // Keep diffuse before specular, preserving the existing hybrid random
        // stream. The loop annotation prevents fixed lobe-count unrolling from
        // duplicating the heavy transport call in the generated ray program.
        [loop]
        for ( uint lobe = 0; lobe < ( cameraPath ? 1u : 2u ); ++lobe ) {
            float3 origin = cameraOrigin;
            float3 direction = cameraDirection;
            float3 throughput = float3( 1 );
            PreviousVertex previous = ( PreviousVertex )0;
            uint maxDepth = Parameters.mFrame.z;
            if ( cameraPath ) {
                random = PixelSampleSeed( pixel, sample );
                GenerateCameraRay( pixel, Random2D( random ), origin, direction );
                float4 lensRight = Effects().mLensRight;
                if ( lensRight.w > 0.0 ) {
                    ApplyDepthOfField( lensRight, Effects().mLensUp, Effects().mLensForward.xyz,
                        Random2D( random ), origin, direction );
                }
            }
            else {
                bool isDiffuse = lobe == 0;
                if ( !found || ( isDiffuse ? !gi : !reflections ) ) {
                    continue;
                }
                if ( isDiffuse && ( surface.mMetallic >= 1.0 || !any( surface.mBase > 0.0 ) ) ) {
                    continue;
                }

                uint lobes = isDiffuse ? DIFFUSE : SPECULAR;
                maxDepth = isDiffuse ? Parameters.mFrame.z : Parameters.mOptions.w;
                sum += SampleDirect( surface, -cameraDirection, random, lobes, false );
                BSDFSample continuation = SampleBSDF( surface, -cameraDirection, random, lobes );
                if ( continuation.mPDF <= 0.0 || !any( continuation.mValue > 0.0 ) ) {
                    continue;
                }

                previous.mPosition = surface.mPosition;
                previous.mBSDFPDF = continuation.mPDF;
                previous.mLightCount = LightCount( false );
                origin = Offset( surface, continuation.mDirection );
                direction = continuation.mDirection;
                throughput = continuation.mValue * saturate( dot( surface.mNormal, direction ) ) / continuation.mPDF;
            }

            float unusedHitDistance;
            sum += throughput * IntegrateWithHitDistance( origin, direction, random, maxDepth,
                cameraPath, previous, unusedHitDistance );
        }
    }

    float3 lighting = sum / float( max( samples, 1u ) );
    if ( cameraPath || gi || reflections ) {
        float3 history = previousSamples > 0 ? RayTextures[Parameters.mHistory].Load( int3( pixel, 0 ) ).rgb : float3( 0 );
        lighting = ( history * float( previousSamples ) + sum ) / float( max( previousSamples + samples, 1u ) );
    }

    // Full paths expose accumulated scene-linear radiance in both outputs;
    // raster hybrid mode keeps indirect and stationary direct histories separate.
    RayImages[Parameters.mAuxiliary][pixel] = float4( lighting, 1 );
    if ( cameraPath ) {
        RayImages[Parameters.mOutput][pixel] = float4( lighting, 1 );
    }
    else {
        RayImages[Parameters.mOutput][pixel] = ResolveHybridDirectHistory( pixel, direct, found );
    }
}

#if MKT_NRD_AVAILABLE && MKT_NRD_TRACE
#include "base/Denoiser_Helpers.slang"
#endif

[shader( "raygeneration" )]
void main() {
    uint2 pixel = DispatchRaysIndex().xy;
    RenderAmbientOcclusion( pixel );

#if MKT_NRD_AVAILABLE && MKT_NRD_TRACE
    // This variant always has a denoiser data buffer. Its entry path owns the
    // progressive fallback too, avoiding a second copy of the full transport loop.
    RenderDenoiserInputs( pixel );
#else
    RenderRawLighting( pixel );
#endif
}
