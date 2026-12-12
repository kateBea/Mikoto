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

// Beauty/hybrid pixel driver: sample budgets, camera rays and progressive history.
// NRD reuses its direct-shadow helpers but owns signal generation in Denoiser_Helpers.

#pragma once

// Options.y carries the enabled hybrid shadow sample count (zero disables it).
// Average the full direct-light estimator so finite emitter sampling retains
// its original energy as the sample budget increases. Each light's visibility
// ray follows the same sampled sun direction or sphere point as its BSDF query.
float3 SampleHybridDirectLighting( Surface surface, float3 toEye, inout PathSampler random ) {
    uint samples = min( Parameters.mOptions.y, kMaxHybridShadowSamplesPerFrame );
    float3 radiance = 0;
    for ( uint sample = 0; sample < samples; ++sample ) {
        radiance += EvaluateAnalyticalDirectLighting( surface, toEye, random, true );
    }
    return radiance / float( max( samples, 1u ) );
}

float4 ResolveHybridDirectHistory( uint2 pixel, float3 direct, bool hasShadowReceiver ) {
    uint samples = min( Parameters.mOptions.y, kMaxHybridShadowSamplesPerFrame );
    if ( !hasShadowReceiver || samples == 0 ) {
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
// Sampling order and the first-bounce PDF/throughput remain the same as TraceIndirectLighting.
void RenderRawLighting( uint2 pixel ) {
    bool isFullPathTracingEnabled = Parameters.mFrame.w != 0;

    bool isGlobalIlluminationEnabled = ( Parameters.mOptions.z & kHybridGiOption ) != 0;
    bool areReflectionsEnabled = ( Parameters.mOptions.z & kHybridReflectionsOption ) != 0;

    uint previousSamples = Parameters.mOptions.x;

    uint sampleCap = Parameters.mOptions.w;
    uint samples = isFullPathTracingEnabled ? min( Parameters.mFrame.y, sampleCap - min( previousSamples, sampleCap ) ) : Parameters.mFrame.y;

    PathSampler random = StartPathSampler( pixel, GetFrameSampleBase() );

    float3 cameraOrigin;
    float3 cameraDirection;

    GenerateCameraRay( pixel, kPixelCenter, cameraOrigin, cameraDirection );

    Hit hit;
    Surface surface = ( Surface )0;

    bool hasPrimarySurface = false;
    float3 direct = float3( 0 );
    if ( !isFullPathTracingEnabled ) {
        // Hybrid raster consumers need the nearest opaque receiver once per
        // pixel. Camera paths perform their own jittered primary intersection.
        hasPrimarySurface = IntersectSurface( cameraOrigin, cameraDirection, RAY_MAX_DISTANCE, random, surface, hit, true );
        if ( hasPrimarySurface && Parameters.mOptions.y != 0 ) {
            direct = SampleHybridDirectLighting( surface, -cameraDirection, random );
        }
    }

    float3 sum = float3( 0 );
    for ( uint sample = 0; sample < samples; ++sample ) {
        // Keep diffuse before specular, preserving the existing hybrid random
        // stream. Both modes enter the same transport call site below.
        for ( uint lobe = 0; lobe < ( isFullPathTracingEnabled ? 1u : kHybridLobeCount ); ++lobe ) {
            float3 origin = cameraOrigin;
            float3 direction = cameraDirection;
            SampledSpectrum throughput = SampledSpectrum( 1 );

            // Camera paths may carry sampled wavelengths; hybrid lighting is RGB.
            SampledWavelengths lambda = RgbWavelengths();
            PreviousVertex previous = ( PreviousVertex )0;
            uint maxDepth = Parameters.mFrame.z;
            if ( isFullPathTracingEnabled ) {
                random = StartPathSampler( pixel, previousSamples + sample );
                lambda = StartWavelengths( random );

                GenerateCameraRay( pixel, random.Get2D(), origin, direction );

                float4 lensRight = GetViewEffects().mLensRight;
                if ( lensRight.w > 0.0 ) {
                    ApplyDepthOfField( lensRight, GetViewEffects().mLensUp, GetViewEffects().mLensForward.xyz, random.Get2D(), origin, direction );
                }
            }
            else {
                bool isDiffuseLobe = lobe == kHybridDiffuseLobeIndex;
                if ( !hasPrimarySurface || ( isDiffuseLobe ? !isGlobalIlluminationEnabled : !areReflectionsEnabled ) ) {
                    continue;
                }

                if ( isDiffuseLobe && ( surface.mMetallic >= 1.0 || !any( surface.mBase > 0.0 ) ) ) {
                    continue;
                }

                uint lobes = isDiffuseLobe ? DIFFUSE : SPECULAR;
                maxDepth = isDiffuseLobe ? Parameters.mFrame.z : Parameters.mOptions.w;
                sum += lambda.ToRgb( SampleDirectLighting( surface, -cameraDirection, random, lambda, lobes, false ) );

                BSDFSample continuation = SampleBSDF( surface, -cameraDirection, random, lambda, lobes );
                if ( continuation.mPDF <= 0.0 || !any( continuation.mValue > 0.0 ) ) {
                    continue;
                }

                previous.mPosition = surface.mPosition;
                previous.mNormal = surface.mNormal;
                previous.mBSDFPDF = continuation.mPDF;
                previous.mLightCount = GetLightCount( false );

                origin = GetOffsetRayOrigin( surface, continuation.mDirection );

                direction = continuation.mDirection;

                throughput = continuation.mValue * saturate( dot( surface.mNormal, direction ) ) / continuation.mPDF;
            }

            float unusedHitDistance;
            sum += lambda.ToRgb( throughput * TracePathWithHitDistance( origin, direction, random, maxDepth, isFullPathTracingEnabled, previous, lambda, unusedHitDistance ) );
        }
    }

    float3 lighting = sum / float( max( samples, 1u ) );
    if ( isFullPathTracingEnabled || isGlobalIlluminationEnabled || areReflectionsEnabled ) {
        float3 history = previousSamples > 0 ? RayTextures[Parameters.mHistory].Load( int3( pixel, 0 ) ).rgb : float3( 0 );
        lighting = ( history * float( previousSamples ) + sum ) / float( max( previousSamples + samples, 1u ) );
    }

    // Full paths expose accumulated scene-linear radiance in both outputs;
    // raster hybrid mode keeps indirect and stationary direct histories separate.
    RayImages[Parameters.mAuxiliary][pixel] = float4( lighting, 1 );
    if ( isFullPathTracingEnabled ) {
        RayImages[Parameters.mOutput][pixel] = float4( lighting, 1 );
    }
    else {
        RayImages[Parameters.mOutput][pixel] = ResolveHybridDirectHistory( pixel, direct, hasPrimarySurface );
    }
}

