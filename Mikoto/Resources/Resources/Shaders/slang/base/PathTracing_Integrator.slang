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

// Unidirectional path tracing (PBRT PathIntegrator::Li, hardware TraceRay).
// Each bounce adds emission (MIS-weighted against the previous vertex's light
// sampling) and one next-event estimate, then continues along a BSDF or phase
// sample:
//
//   L += beta ( w_bsdf L_e + L_d ),   beta *= f |cos| / pdf
//
// L and beta are SampledSpectrum at the path's wavelengths lambda ( PBRT 4.5.4 ): four sampled
// wavelengths in spectral rendering, the RGB channels otherwise ( pbrt/Spectrum.slang ). Colours
// enter as spectra where light is emitted or scattered; the caller films L back to RGB.
//
// Ref: https://pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/A_Better_Path_Tracer

#pragma once

#include "PathTracing_Bssrdf.slang"

// Quadrature steps for the atmosphere along each path segment.
static const uint kPathAtmosphereIntegrationSteps = 16u;

// What a camera ray sees when it misses: hidden, the environment, or the
// environment blurred over a cone of half-angle a (a = roughness-like width in
// prefilter mode, otherwise a cubemap-mip footprint). Cone directions are sampled
// with cos theta uniform in [ cos a, 1 ], so accumulation averages the blur.
// Indirect lighting always uses the unblurred environment.
float3 EvaluateCameraBackground( float3 direction, inout PathSampler random ) {
    float3 isPrimaryBackgroundMiss = GetViewEffects().mBackground.xyz;
    if ( isPrimaryBackgroundMiss.z != 0.0 ) {
        return float3( 0.0 );
    }

    if ( isPrimaryBackgroundMiss.x > 0.0 ) {
        // Filter radiance directions only after a camera miss: silhouettes and
        // secondary-ray illumination must not inherit this artistic blur.
        // Progressive accumulation averages the cone samples without allocating
        // raster IBL targets. Prefilter mode uses a roughness-like angular width;
        // ordinary sky mode approximates a cubemap mip's growing footprint.
        float angle = isPrimaryBackgroundMiss.y != 0.0
                          ? pow( saturate( isPrimaryBackgroundMiss.x / 8.0 ), 2.0 ) * ( PI * 0.5 )
                          : min( ( exp2( isPrimaryBackgroundMiss.x ) - 1.0 ) / 512.0, PI * 0.5 );
        float cosine = lerp( 1.0, cos( angle ), random.Get1D() );
        direction = Hemisphere( direction, cosine, random.Get1D() * 2.0 * PI );
    }

    return EvaluateEnvironmentRadiance( direction, true );
}

// Russian roulette after kPathRouletteStartDepth bounces: survive with
//
//   q = min( max( beta * etaScale ), kPathRouletteSurvivalCap )
//
// and divide beta by q, which keeps the estimator unbiased. etaScale undoes the eta^2 radiance
// scaling of refractions so paths inside glass are not killed early. PBRT only rolls when
// q < 1; the cap ( as vk_gltf_renderer's RR_PCONT_CAP ) also ends bright paths, so a warp is
// not held by its one path that bounces to the limit.
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/main/shaders/pathtrace_functions.h.slang
// KHR_materials_dispersion and OpenPBR: Cauchy's n( lambda ) = A + B / lambda^2 through the
// material's index n_d at the Fraunhofer d line, with the Abbe number V_d = 20 / dispersion:
//
//   B = ( n_d - 1 ) / ( V_d ( lambda_F^-2 - lambda_C^-2 ) ),   A = n_d - B / lambda_d^2
//
// https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_dispersion
static const float kFraunhoferC = 656.3;// nm
static const float kFraunhoferD = 587.6;
static const float kFraunhoferF = 486.1;
static const float kDispersionAbbeScale = 20.0;

float GetDispersiveIOR( float ior, float dispersion, float wavelength ) {
    float abbe = kDispersionAbbeScale / dispersion;
    float b = ( ior - 1.0 ) / ( abbe * ( 1.0 / ( kFraunhoferF * kFraunhoferF ) - 1.0 / ( kFraunhoferC * kFraunhoferC ) ) );
    float a = ior - b / ( kFraunhoferD * kFraunhoferD );
    return a + b / ( wavelength * wavelength );
}

bool ApplyRussianRoulette( inout SampledSpectrum throughput, float etaScale, uint depth, inout PathSampler random ) {
    float survive = min( MaxComponent( throughput * etaScale ), kPathRouletteSurvivalCap );
    if ( survive <= 0.0 ) {
        return false;
    }

    if ( depth > kPathRouletteStartDepth ) {
        if ( random.Get1D() >= survive ) {
            return false;
        }
        throughput /= survive;
    }

    return true;
}

// The transport loop. The previous vertex's sampling context is kept for both
// emitter hits and sky misses, so their MIS weights use the pdf that generated
// the ray. Also returns the first-hit distance as the denoiser's hit-distance guide.
//
// One inlinable loop on purpose: splitting it per bounce (as NVIDIA's
// pathTrace / pathTraceOneBounce does) duplicated the large Surface and broke
// pipeline creation. For the same reason each bounce has one intersection and one
// scattering site, whatever kind of vertex it is. RNG order and bounce accounting follow PBRT.
// Ref: https://github.com/nvpro-samples/vk_gltf_renderer/blob/8c0ef8357b19acd05f5ae988a6c9cb912f39909b/shaders/gltf_pathtrace.slang#L693
SampledSpectrum TracePathWithHitDistance(
    float3 origin, float3 direction, inout PathSampler random, uint maxDepth,
    bool isCameraPath, PreviousVertex previous, SampledWavelengths lambda, out float firstHitDistance ) {
    float etaScale = 1.0;

    firstHitDistance = kMaxDenoiserHitDistance;
    SampledSpectrum radiance = SampledSpectrum( 0.0 );
    SampledSpectrum throughput = SampledSpectrum( 1.0 );

    MediumStack media = LoadCameraMedia();

    uint depth = 0;
    uint nullCrossings = 0;
    bool isDispersed = false;

    while ( true ) {
        // Intersection and medium segment: stop free flight at the nearest surface.
        // Find the surface first so medium sampling can stop at its boundary.
        Surface surface;
        Hit hit;

        bool hasSurfaceIntersection = IntersectSurface( origin, direction, RAY_MAX_DISTANCE, random, surface, hit );
        if ( depth == 0 && nullCrossings == 0 ) {
            firstHitDistance = hasSurfaceIntersection ? min( hit.mDistance, kMaxDenoiserHitDistance ) : kMaxDenoiserHitDistance;
        }

        MediumState medium = GetMediumState( media, media.mCount );

        bool hasMediumScatteringEvent;
        float distance;
        SampledSpectrum mediumWeight;
        uint fogMedium = kInvalidVolumeIndex;

        if ( media.mCount == 0 && GetSceneVolumeCount() != 0 ) {
            // Delta tracking takes a varying number of steps: they draw from a generator seeded by
            // two fixed sampler dimensions ( PBRT VolPathIntegrator::Li ).
            PcgRng tracking = MakeSegmentRng( random.Get1D(), random.Get1D() );
            hasMediumScatteringEvent = SampleSceneFog( origin, direction, hasSurfaceIntersection ? hit.mDistance : RAY_MAX_DISTANCE, tracking, lambda, distance, mediumWeight, fogMedium );
        }
        else {
            float2 mediumSample = random.Get2D();
            hasMediumScatteringEvent = SampleHomogeneousMedium( medium, lambda, hasSurfaceIntersection ? hit.mDistance : RAY_MAX_DISTANCE, mediumSample, distance, mediumWeight );
        }

        throughput *= mediumWeight;
        if ( !any( throughput > 0.0 ) ) {
            break;
        }

        // Do not run the existing planetary-air integral through glass interiors.
        if ( HasAtmosphere() && media.mCount == 0 && ( hasSurfaceIntersection || hasMediumScatteringEvent ) ) {
            AtmosphereData atmosphere = Atmosphere();
            if ( atmosphere.mView.y > 0.5 ) {
                float3 planetOrigin = GetAtmosphereWorldOrigin( atmosphere, origin );
                float entry = max( 0, AtmosEntryDistance( atmosphere, planetOrigin, direction ) );
                float range = min( distance * atmosphere.mRadii.z, entry + atmosphere.mGround.w );

                AtmosIntegration air = AtmosIntegrate( atmosphere, planetOrigin, direction, atmosphere.mSunDirection.xyz, range, kPathAtmosphereIntegrationSteps, true, false, false );

                // In-scattered sunlight is an illuminant spectrum; the air's transmittance an albedo-like one.
                radiance += throughput * lambda.Illuminant( air.mRadiance * atmosphere.mSunIlluminance.xyz );
                throughput *= lambda.Albedo( air.mTransmittance );
            }
        }

        // The scattering vertex of this bounce is a medium event or the surface that was hit.
        // `surface` holds either, so the one scattering site below serves both.
        bool isMediumVertex = hasMediumScatteringEvent;
        bool shouldReceiveShadows = true;

        if ( isMediumVertex ) {
            // A medium event consumes one bounce and samples a phase function.
            if ( depth >= maxDepth ) {
                break;
            }

            surface = ( Surface )0;
            surface.mModel = MATERIAL_MEDIUM;
            surface.mPosition = origin + distance * direction;
            surface.mAnisotropy = medium.mAnisotropy;

            if ( fogMedium != kInvalidVolumeIndex ) {
                VolumeRecord fog = LoadVolume( Parameters.mVolumes, fogMedium );
                surface.mAnisotropy = fog.mScatteringPhase.w;
                shouldReceiveShadows = fog.mFlags.w != 0;
            }
        }
        else {
            // Miss/emission stage: connect BSDF-sampled paths to the light strategy.
            // Sky and emitter hits use the previous vertex's PDF for MIS.
            if ( !hasSurfaceIntersection ) {
                bool isPrimaryBackgroundMiss = isCameraPath && depth == 0;
                float weight = previous.mBSDFPDF > 0.0 && previous.mLightCount > 0
                                   ? PowerHeuristic( previous.mBSDFPDF, GetEnvironmentSamplingPDF( previous.mLightCount, direction ) )
                                   : 1.0;
                radiance += throughput * weight * lambda.Illuminant( isPrimaryBackgroundMiss ? EvaluateCameraBackground( direction, random ) : EvaluateEnvironmentRadiance( direction ) );
                break;
            }

            // An IOR-one boundary only changes the medium; it consumes no scattering depth.
            // A null boundary updates the active medium without consuming a scattering bounce. The
            // crossing limit bounds malformed or deeply nested geometry traversal.
            if ( IsNullMediumBoundary( surface, media ) ) {
                if ( ++nullCrossings > kPathBoundaryCrossingLimit || !CrossMediumBoundary( media, surface ) ) {
                    break;
                }
                origin = GetOffsetRayOrigin( surface, direction );
                continue;
            }

            // Account for emitter hits using the previous scattering PDF. Multiple-importance
            // weighting balances this path against explicit light sampling.
            if ( any( surface.mEmission > 0.0 ) ) {
                float weight = previous.mBSDFPDF > 0.0 && previous.mLightCount > 0
                                   ? PowerHeuristic( previous.mBSDFPDF, GetEmitterSamplingPDF( hit.mTriangle, surface, previous.mPosition, previous.mNormal, previous.mLightCount ) )
                                   : 1.0;
                radiance += throughput * lambda.Illuminant( surface.mEmission ) * weight;
            }

            // A terminal ray still sees emission, but does not create another scattering event.
            if ( depth >= maxDepth || surface.mIsEmissionOnly ) {
                break;
            }

            // A dispersive dielectric refracts each wavelength differently: the index follows the
            // hero wavelength, and the others end here, as PBRT's TerminateSecondary ( 4.5.4 ) does:
            // their lanes drop and the hero's estimate stands for all four.
            if ( kPathDispersion && surface.mDispersion > 0.0 && lambda.IsSpectral() && !surface.mIsThinWalled ) {
                surface.mIOR = GetDispersiveIOR( surface.mIOR, surface.mDispersion, lambda.mLambda.x );

                if ( !isDispersed ) {
                    throughput *= SampledSpectrum( float( kSpectrumSamples ), 0.0, 0.0, 0.0 );
                    isDispersed = true;
                }
            }

            float materialIOR = surface.mIOR;
            if ( kPathTransmission && surface.mModel == MATERIAL_DIELECTRIC && !surface.mIsThinWalled ) {
                float outside = GetMediumState( media, surface.mIsFrontFace ? media.mCount : ( media.mCount > 1 ? media.mCount - 1 : 0 ) ).mIOR;
                surface.mIOR = materialIOR / outside;
            }
        }

        // Next-event estimation, then the BSDF ( or phase function ) continuation, each with the
        // same lobe PDF. This is the loop's only scattering site ( see the note on shader size in
        // PathTracing_Common.slang ): a subsurface entry runs it a second time, from the exit point
        // its BSSRDF sample picks, so it takes at most two passes.
        float3 view = -direction;
        bool isSubsurfaceExit = false;
        bool isPathAlive = true;
        BSDFSample sample;

        while ( true ) {
            radiance += throughput * SampleDirectLighting( surface, view, random, lambda, ALL_LOBES, true, media, shouldReceiveShadows );
            sample = SampleBSDF( surface, view, random, lambda );

            if ( sample.mPDF <= 0.0 || !any( sample.mValue > 0.0 ) ) {
                isPathAlive = false;
                break;
            }

            throughput *= sample.mValue * GetScatteringCosine( surface, sample.mDirection ) / sample.mPDF;

            if ( !kPathSubsurface || isMediumVertex || isSubsurfaceExit || !sample.mIsTransmitted || surface.mModel != MATERIAL_SUBSURFACE ) {
                break;
            }

            // Subsurface: the path leaves from an exit point near the entry, seen along its normal.
            Surface exit;
            SampledSpectrum weight;

            etaScale *= sample.mEta * sample.mEta;

            if ( !SampleBssrdf( surface, random, lambda, exit, weight ) ) {
                isPathAlive = false;
                break;
            }

            throughput *= weight;
            surface = exit;
            view = surface.mNormal;
            isSubsurfaceExit = true;
        }

        if ( !isPathAlive ) {
            break;
        }

        // Transmission may change the active medium. Update that state before offsetting and
        // continuing the ray.
        if ( isSubsurfaceExit ) {
            etaScale /= surface.mIOR * surface.mIOR;
        }
        else if ( !isMediumVertex && sample.mIsTransmitted ) {
            etaScale *= sample.mEta * sample.mEta;

            if ( surface.mIsThinWalled ) {
                // ThinDielectric has no interior segment; thickness supplies optional absorption.
                throughput *= exp( -lambda.Unbounded( surface.mAbsorption ) * surface.mThickness / max( abs( dot( surface.mNormal, sample.mDirection ) ), 1e-6 ) );
            }
            else if ( kPathTransmission && surface.mModel == MATERIAL_DIELECTRIC ) {
                if ( !CrossMediumBoundary( media, surface ) ) {
                    break;
                }
            }
        }

        // Russian roulette preserves expected radiance by compensating survivors.
        if ( !ApplyRussianRoulette( throughput, etaScale, ++depth, random ) ) {
            break;
        }

        previous.mPosition = surface.mPosition;
        previous.mNormal = GetLightContextNormal( surface );
        previous.mBSDFPDF = sample.mIsDelta ? 0.0 : sample.mPDF;
        previous.mLightCount = GetLightCount();

        // A medium vertex continues from where it scattered, a surface from just off its side.
        origin = isMediumVertex ? surface.mPosition : GetOffsetRayOrigin( surface, sample.mDirection );

        direction = sample.mDirection;
    }

    return radiance;
}

SampledSpectrum TracePath(
    float3 origin, float3 direction,
    inout PathSampler random, uint maxDepth,
    bool isCameraPath, PreviousVertex previous, SampledWavelengths lambda ) {
    float unused;
    return TracePathWithHitDistance( origin, direction, random, maxDepth, isCameraPath, previous, lambda, unused );
}

// Hybrid GI/reflections from a raster surface: indirect transport only (raster
// already shades punctual direct light). Emitters and sky are light-sampled with
// the requested lobes and the first BSDF pdf is handed to the transport loop so
// its MIS weights stay exact.
SampledSpectrum TraceIndirectLighting( Surface surface, float3 view, inout PathSampler random, SampledWavelengths lambda, uint lobes, uint maxDepth ) {
    // Raster already supplies punctual direct lighting. Sample only emitters/sky
    // here, then hand the exact first-lobe PDF to the shared transport loop.
    if ( lobes == DIFFUSE && ( surface.mMetallic >= 1.0 || !any( surface.mBase > 0.0 ) ) ) {
        return SampledSpectrum( 0.0 );
    }

    SampledSpectrum radiance = SampleDirectLighting( surface, view, random, lambda, lobes, false );
    BSDFSample sample = SampleBSDF( surface, view, random, lambda, lobes );
    if ( sample.mPDF > 0.0 && any( sample.mValue > 0.0 ) ) {
        PreviousVertex previous;
        previous.mPosition = surface.mPosition;
        previous.mNormal = surface.mNormal;
        previous.mBSDFPDF = sample.mPDF;
        previous.mLightCount = GetLightCount( false );

        radiance += TracePath( GetOffsetRayOrigin( surface, sample.mDirection ), sample.mDirection, random, maxDepth, false, previous, lambda ) * sample.mValue * saturate( dot( surface.mNormal, sample.mDirection ) ) / sample.mPDF;
    }

    return radiance;
}
