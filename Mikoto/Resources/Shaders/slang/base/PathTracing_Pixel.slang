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

#include "Luminance.slang"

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

// Salt of the AOVs' own sample stream, so their jitter does not take the beauty's dimensions.
static const uint kAovSeedSalt = 0x41564f53u;

// Weights a frame's value into a running mean of previousSamples, as the beauty accumulates.
float4 AccumulateAov( uint image, uint2 pixel, float4 value, uint previousSamples, uint samples ) {
    float4 history = previousSamples > 0 ? RayImages[image][pixel] : float4( 0.0 );
    return ( history * float( previousSamples ) + value * float( samples ) ) / float( previousSamples + samples );
}

/** Each pixel's first surface ( Parameters.mAovImages.w != 0 ), written beside the beauty for reference
 *  renders and as OIDN's guides:
 *
 *    x  diffuse albedo, rgb, and the hit distance along the camera ray times coverage, a
 *    y  shading normal ( world ), xyz, and coverage, a: the share of samples that hit a surface
 *    z  specular albedo, rgb
 *
 *  Albedos are the denoisers' guides ( GetSurfaceGuideAlbedos ). Each frame adds one jittered pinhole
 *  hit with the weight of the beauty's samples, so the layers are antialiased like the beauty; the
 *  mean depth over the hits is x.a / y.a. Coverage and alpha follow deterministic coverage, as the
 *  other guides do. */
#if defined( MKT_PATH_AOVS )
void RenderPathAovs( uint2 pixel, uint previousSamples, uint samples ) {
    if ( Parameters.mAovImages.w == 0 || samples == 0 ) {
        return;
    }

    PathSampler guide = StartPathSampler( pixel, previousSamples, kAovSeedSalt );
    float3 origin;
    float3 direction;
    GenerateCameraRay( pixel, guide.Get2D(), origin, direction );

    Surface surface;
    Hit hit;
    float3 diffuse = float3( 0.0 );
    float3 specular = float3( 0.0 );
    float4 normal = float4( 0.0 );
    float depth = 0.0;

    if ( IntersectSurface( origin, direction, RAY_MAX_DISTANCE, guide, surface, hit, false, false, true ) ) {
        GetSurfaceGuideAlbedos( surface, dot( surface.mNormal, -direction ), diffuse, specular );
        normal = float4( surface.mNormal, 1.0 );
        depth = hit.mDistance;
    }

    uint4 images = Parameters.mAovImages;
    RayImages[images.x][pixel] = AccumulateAov( images.x, pixel, float4( diffuse, depth ), previousSamples, samples );
    RayImages[images.y][pixel] = AccumulateAov( images.y, pixel, normal, previousSamples, samples );
    RayImages[images.z][pixel] = AccumulateAov( images.z, pixel, float4( specular, 1.0 ), previousSamples, samples );
}
#endif

// The same for hybrid lighting, whose first surface is raster's: the one its light is gathered at.
void RenderHybridAovs( uint2 pixel, bool hasSurface, Surface surface, float3 toEye ) {
    uint4 images = Parameters.mAovImages;
    if ( images.w == 0 ) {
        return;
    }

    float3 diffuse = float3( 0.0 );
    float3 specular = float3( 0.0 );
    if ( hasSurface ) {
        GetSurfaceGuideAlbedos( surface, dot( surface.mNormal, toEye ), diffuse, specular );
    }

    RayImages[images.x][pixel] = float4( diffuse, hasSurface ? length( surface.mPosition - Parameters.mCamera.xyz ) : 0.0 );
    RayImages[images.y][pixel] = hasSurface ? float4( surface.mNormal, 1.0 ) : float4( 0.0 );
    RayImages[images.z][pixel] = float4( specular, 1.0 );
}

// Firefly clamp: a camera sample brighter than the cap is scaled down to it, by luminance so its
// colour stays. The cap is the user's ( Parameters.mSampling.x ) or, in auto mode, a multiple of the
// pixel's running mean ( mSampling.y ), which leaves converged highlights alone and only trims the
// rare paths far above their pixel. Both bias the estimate towards darker.
static const float kMinFireflyCap = 1.0e-4;

float GetFireflyCap( float3 runningMean, bool hasHistory ) {
    if ( Parameters.mSampling.y > 0.0 ) {
        return hasHistory ? max( GetLuminance( runningMean ) * Parameters.mSampling.y, kMinFireflyCap ) : 0.0;
    }
    return Parameters.mSampling.x;
}

float3 ClampFirefly( float3 value, float cap ) {
    float luminance = GetLuminance( value );
    return cap > 0.0 && luminance > cap ? value * ( cap / luminance ) : value;
}

// Adaptive sampling keeps per pixel ( Parameters.mSamplingImages.x ): x its sample count, y the mean
// of its samples' squared luminance, z their mean luminance. A pixel stops once the relative standard
// error of its mean, sqrt( ( E[ L² ] - E[ L ]² ) / n ) / E[ L ], falls under the threshold
// ( mSampling.z ), after a minimum count so a lucky start is not taken for convergence.
static const uint kAdaptiveMinSamples = 16;
static const float kAdaptiveMinLuminance = 1.0e-4;

bool IsPixelConverged( float4 stats ) {
    float count = stats.x;
    if ( count < float( kAdaptiveMinSamples ) ) {
        return false;
    }
    float variance = max( stats.y - stats.z * stats.z, 0.0 );
    return sqrt( variance / count ) / max( stats.z, kAdaptiveMinLuminance ) < Parameters.mSampling.z;
}

// Camera paths and both hybrid lobes enter transport at ONE call site.
// Inlining separate path/GI/reflection entry functions cloned the complete
// material/volume/subsurface integrator three times. With sheen and per-map UV
// transforms the ordinary ray program grew enough that Vulkan pipeline creation
// failed, even before project selection. A dynamic lobe loop keeps the shader
// compact without forcing large Surface records through noinline call frames.
// Sampling order and the first-bounce PDF/throughput remain the same as TraceIndirectLighting.
void RenderRawLighting( uint2 pixel ) {
    // Known when the shader is compiled, so what only the other mode needs is left out of it.
    const bool isFullPathTracingEnabled = MKT_PATH_CAMERA;

#if defined( MKT_PATH_GUIDING )
    // Reference paths learn the guide and draw from it ( PathGuiding.slang ).
    gPathGuiding = isFullPathTracingEnabled;
#endif

    bool isGlobalIlluminationEnabled = ( Parameters.mOptions.z & kHybridGiOption ) != 0;
    bool areReflectionsEnabled = ( Parameters.mOptions.z & kHybridReflectionsOption ) != 0;

    uint previousSamples = Parameters.mOptions.x;

    uint sampleCap = Parameters.mOptions.w;
    uint samples = isFullPathTracingEnabled ? min( Parameters.mFrame.y, sampleCap - min( previousSamples, sampleCap ) ) : Parameters.mFrame.y;

    // Hybrid lighting may gather indirect light in fewer pixels; every pixel has its own direct light.
    bool isIndirectPixel = isFullPathTracingEnabled || IsIndirectPixel( pixel );
    uint2 indirectPixel = isFullPathTracingEnabled ? pixel : GetIndirectPixel( pixel );
    if ( !isIndirectPixel ) {
        samples = 0;
    }

    // Adaptive sampling counts per pixel: a converged pixel takes no more samples and keeps its mean.
    uint statsImage = Parameters.mSamplingImages.x;
    bool isAdaptive = isFullPathTracingEnabled && Parameters.mSampling.z > 0.0 && statsImage != 0;
    float4 stats = float4( 0.0 );
    if ( isAdaptive && previousSamples > 0 ) {
        stats = RayImages[statsImage][pixel];
        // Where the picture has faded into a finer scene, a pixel has no more samples than the picture.
        previousSamples = min( uint( stats.x ), previousSamples );
        stats.x = float( previousSamples );
        samples = IsPixelConverged( stats ) ? 0u : samples;
    }

    bool hasHistory = previousSamples > 0;
    float3 runningMean = hasHistory ? RayTextures[Parameters.mHistory].Load( int3( indirectPixel, 0 ) ).rgb : float3( 0 );
    float fireflyCap = isFullPathTracingEnabled ? GetFireflyCap( runningMean, hasHistory ) : 0.0;
    float squaredLuminanceSum = 0.0;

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
        hasPrimarySurface = IntersectFirstSurface( pixel, cameraOrigin, cameraDirection, random, surface, hit );

        // Raster lights the anime look's suns and lamps itself, and wants the light around it from here.
        if ( kPathDrawn && hasPrimarySurface && surface.mModel == SurfaceModelAnime ) {
            BeginDrawnLook( surface, hit, -cameraDirection );
        }
        if ( hasPrimarySurface && Parameters.mOptions.y != 0 ) {
            direct = SampleHybridDirectLighting( surface, -cameraDirection, random );
        }
        RenderHybridAovs( pixel, hasPrimarySurface, surface, -cameraDirection );
        WriteUpscaleGuides( pixel, hasPrimarySurface, surface, -cameraDirection );
    }

    // Raster's indirect light ends in the radiance cache; a reference never does.
    gRadianceCacheMode = isFullPathTracingEnabled ? kRadianceCacheOff : GetFrameRadianceCacheMode();

    DrawnLook look = gLook;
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
                random = StartPathSampler( pixel, Parameters.mSamplingImages.y + previousSamples + sample );
                lambda = StartWavelengths( random );

                float2 jitter = random.Get2D();
                float shutterTime = Parameters.mShutter.w != 0.0 ? random.Get1D() : 1.0;
                GenerateShutterCameraRay( pixel, jitter, shutterTime, origin, direction );

                ThinLens lens = GetViewEffects().mLens;
                if ( !lens.IsPinhole() ) {
                    ApplyDepthOfField( lens, random.Get2D(), origin, direction );
                }
            }
            else {
                bool isDiffuseLobe = lobe == kHybridDiffuseLobeIndex;
                if ( !hasPrimarySurface || ( isDiffuseLobe ? !isGlobalIlluminationEnabled : !areReflectionsEnabled ) ) {
                    continue;
                }

                if ( isDiffuseLobe && ( surface.mOpenPbr.mMetalness >= 1.0 || !any( surface.mOpenPbr.mBaseColor * surface.mOpenPbr.mBaseWeight > 0.0 ) ) ) {
                    continue;
                }

                uint lobes = isDiffuseLobe ? DIFFUSE : SPECULAR;
                gLook = look;// the last path had looks of its own
                maxDepth = isDiffuseLobe ? Parameters.mFrame.z : Parameters.mOptions.w;
                sum += lambda.ToRgb( SampleDirectLighting( surface, -cameraDirection, random, lambda, lobes, false ) );

                BSDFSample continuation = SampleBSDF( surface, -cameraDirection, random, lambda, lobes );
                if ( continuation.mPDF <= 0.0 || !any( continuation.mValue > 0.0 ) ) {
                    continue;
                }

                previous.mPosition = surface.mPosition;
                previous.mNormal = GetLightContextNormal( surface );
                previous.mBSDFPDF = continuation.mPDF;
                previous.mIsSpread = isDiffuseLobe || !( continuation.mIsDelta || IsSeenThrough( continuation.mPDF ) );
                previous.mLightCount = GetLightCount( false );

                origin = GetOffsetRayOrigin( surface, continuation.mDirection );

                direction = continuation.mDirection;

                throughput = continuation.mValue * GetScatteringCosine( surface, direction ) / continuation.mPDF;
                gDrawnReach = GetDrawnReach();
            }

            float unusedHitDistance;
            float3 value = lambda.ToRgb( throughput * TracePathWithHitDistance( origin, direction, random, maxDepth, isFullPathTracingEnabled, previous, lambda, unusedHitDistance ) );
            value = ClampFirefly( value, fireflyCap );
            float luminance = GetLuminance( value );
            squaredLuminanceSum += luminance * luminance;
            sum += value;
        }
    }

    float3 lighting = sum / float( max( samples, 1u ) );
    if ( isFullPathTracingEnabled || isGlobalIlluminationEnabled || areReflectionsEnabled ) {
        lighting = ( runningMean * float( previousSamples ) + sum ) / float( max( previousSamples + samples, 1u ) );
    }

    if ( isAdaptive ) {
        float count = float( previousSamples + samples );
        float squared = ( stats.y * float( previousSamples ) + squaredLuminanceSum ) / max( count, 1.0 );
        RayImages[statsImage][pixel] = float4( count, squared, GetLuminance( lighting ), 0.0 );
    }

    // Full paths expose accumulated scene-linear radiance in both outputs;
    // raster hybrid mode keeps indirect and stationary direct histories separate.
    if ( isIndirectPixel ) {
        RayImages[Parameters.mAuxiliary][indirectPixel] = float4( lighting, 1 );
    }

    if ( isFullPathTracingEnabled ) {
        RayImages[Parameters.mOutput][pixel] = float4( lighting, 1 );
#if defined( MKT_PATH_AOVS )
        RenderPathAovs( pixel, previousSamples, samples );
#endif
    }
    else {
        RayImages[Parameters.mOutput][pixel] = ResolveHybridDirectHistory( pixel, direct, hasPrimarySurface );
    }
}

