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

// Unidirectional path tracing (PBRT PathIntegrator::Li, RGB, hardware TraceRay).
// Each bounce adds emission (MIS-weighted against the previous vertex's light
// sampling) and one next-event estimate, then continues along a BSDF or phase
// sample:
//
//   L += beta ( w_bsdf L_e + L_d ),   beta *= f |cos| / pdf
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
float3 EvaluateCameraBackground( float3 direction, inout uint random ) {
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
        float cosine = lerp( 1.0, cos( angle ), SamplePCG1D( random ) );
        direction = Hemisphere( direction, cosine, SamplePCG1D( random ) * 2.0 * PI );
    }

    return EvaluateEnvironmentRadiance( direction, true );
}

// Russian roulette after kPathRouletteStartDepth bounces: survive with
// q = max( beta * etaScale ) and divide beta by q, which keeps the estimator
// unbiased. etaScale undoes the eta^2 radiance scaling of refractions so paths
// inside glass are not killed early.
bool ApplyRussianRoulette( inout float3 throughput, float etaScale, uint depth, inout uint random ) {
    float survive = MaxComponent( throughput * etaScale );
    if ( survive <= 0.0 ) {
        return false;
    }

    if ( depth > kPathRouletteStartDepth && survive < 1.0 ) {
        if ( SamplePCG1D( random ) >= survive ) {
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
// pipeline creation. RNG order and bounce accounting follow PBRT.
// Ref: https://github.com/nvpro-samples/vk_gltf_renderer/blob/8c0ef8357b19acd05f5ae988a6c9cb912f39909b/shaders/gltf_pathtrace.slang#L693
float3 TracePathWithHitDistance(
    float3 origin, float3 direction, inout uint random, uint maxDepth,
    bool isCameraPath, PreviousVertex previous, out float firstHitDistance ) {
    float etaScale = 1.0;

    firstHitDistance = kMaxDenoiserHitDistance;
    float3 radiance = float3( 0.0 );
    float3 throughput = float3( 1.0 );

    MediumStack media = ( MediumStack )0;

    uint depth = 0;
    uint nullCrossings = 0;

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
        float3 mediumWeight;
        uint fogMedium = kInvalidVolumeIndex;

        if ( media.mCount == 0 && VolumeCount( Parameters.mVolumes ) != 0 ) {
            hasMediumScatteringEvent = SampleSceneFog( origin, direction, hasSurfaceIntersection ? hit.mDistance : RAY_MAX_DISTANCE, random, distance, mediumWeight, fogMedium );
        }
        else {
            float2 mediumSample = SamplePCG2D( random );
            hasMediumScatteringEvent = SampleHomogeneousMedium( medium, hasSurfaceIntersection ? hit.mDistance : RAY_MAX_DISTANCE, mediumSample, distance, mediumWeight );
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

                radiance += throughput * air.mRadiance * atmosphere.mSunIlluminance.xyz;
                throughput *= air.mTransmittance;
            }
        }

        // A medium event consumes one bounce and samples a phase function.
        if ( hasMediumScatteringEvent ) {
            if ( depth >= maxDepth ) {
                break;
            }

            Surface event = ( Surface )0;

            event.mModel = MATERIAL_MEDIUM;
            event.mPosition = origin + distance * direction;
            event.mAnisotropy = medium.mAnisotropy;

            bool shouldReceiveShadows = true;
            if ( fogMedium != kInvalidVolumeIndex ) {
                VolumeRecord fog = LoadVolume( Parameters.mVolumes, fogMedium );
                event.mAnisotropy = fog.mScatteringPhase.w;
                shouldReceiveShadows = fog.mFlags.w != 0;
            }

            radiance += throughput * SampleDirectLighting( event, -direction, random, ALL_LOBES, true, media, shouldReceiveShadows );

            BSDFSample phase = SampleBSDF( event, -direction, random );
            if ( phase.mPDF <= 0.0 ) {
                break;
            }

            throughput *= phase.mValue / phase.mPDF;

            previous.mPosition = event.mPosition;
            previous.mBSDFPDF = phase.mPDF;
            previous.mLightCount = GetLightCount();

            origin = event.mPosition;

            direction = phase.mDirection;

            if ( !ApplyRussianRoulette( throughput, etaScale, ++depth, random ) ) {
                break;
            }

            continue;
        }

        // Miss/emission stage: connect BSDF-sampled paths to the light strategy.
        // Sky and emitter hits use the previous vertex's PDF for MIS.
        if ( !hasSurfaceIntersection ) {
            bool isPrimaryBackgroundMiss = isCameraPath && depth == 0;
            float weight = previous.mBSDFPDF > 0.0 && previous.mLightCount > 0
                               ? PowerHeuristic( previous.mBSDFPDF, GetEnvironmentSamplingPDF( previous.mLightCount ) )
                               : 1.0;
            radiance += throughput * weight * ( isPrimaryBackgroundMiss ? EvaluateCameraBackground( direction, random ) : EvaluateEnvironmentRadiance( direction ) );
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
                               ? PowerHeuristic( previous.mBSDFPDF, GetEmitterSamplingPDF( hit.mTriangle, surface, previous.mPosition, previous.mLightCount ) )
                               : 1.0;
            radiance += throughput * surface.mEmission * weight;
        }

        // A terminal ray still sees emission, but does not create another scattering event.
        if ( depth >= maxDepth || surface.mIsEmissionOnly ) {
            break;
        }

        float materialIOR = surface.mIOR;
        if ( surface.mModel == MATERIAL_DIELECTRIC && !surface.mIsThinWalled ) {
            float outside = GetMediumState( media, surface.mIsFrontFace ? media.mCount : ( media.mCount > 1 ? media.mCount - 1 : 0 ) ).mIOR;
            surface.mIOR = materialIOR / outside;
        }

        // Next-event estimation, then BSDF continuation. Each uses the same lobe PDF.
        radiance += throughput * SampleDirectLighting( surface, -direction, random, ALL_LOBES, true, media );
        BSDFSample sample = SampleBSDF( surface, -direction, random );
        if ( sample.mPDF <= 0.0 || !any( sample.mValue > 0.0 ) ) {
            break;
        }

        throughput *= sample.mValue * abs( dot( surface.mNormal, sample.mDirection ) ) / sample.mPDF;

        // Transmission may change the active medium or select a subsurface exit point. Update
        // that state before offsetting and continuing the ray.
        if ( sample.mIsTransmitted ) {
            etaScale *= sample.mEta * sample.mEta;
            if ( surface.mModel == MATERIAL_SUBSURFACE ) {
                Surface exit;
                float3 weight;

                if ( !SampleBssrdf( surface, random, exit, weight ) ) {
                    break;
                }

                throughput *= weight;
                surface = exit;
                radiance += throughput * SampleDirectLighting( surface, surface.mNormal, random, ALL_LOBES, true, media );

                sample = SampleBSDF( surface, surface.mNormal, random );
                if ( sample.mPDF <= 0.0 ) {
                    break;
                }

                throughput *= sample.mValue * abs( dot( surface.mNormal, sample.mDirection ) ) / sample.mPDF;
                etaScale /= surface.mIOR * surface.mIOR;
            }
            else if ( surface.mIsThinWalled ) {
                // ThinDielectric has no interior segment; thickness supplies optional absorption.
                throughput *= exp( -surface.mAbsorption * surface.mThickness / max( abs( dot( surface.mNormal, sample.mDirection ) ), 1e-6 ) );
            }
            else if ( surface.mModel == MATERIAL_DIELECTRIC ) {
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
        previous.mBSDFPDF = sample.mIsDelta ? 0.0 : sample.mPDF;
        previous.mLightCount = GetLightCount();

        origin = GetOffsetRayOrigin( surface, sample.mDirection );

        direction = sample.mDirection;
    }

    return radiance;
}

float3 TracePath(
    float3 origin, float3 direction,
    inout uint random, uint maxDepth,
    bool isCameraPath, PreviousVertex previous ) {
    float unused;
    return TracePathWithHitDistance( origin, direction, random, maxDepth, isCameraPath, previous, unused );
}

// Hybrid GI/reflections from a raster surface: indirect transport only (raster
// already shades punctual direct light). Emitters and sky are light-sampled with
// the requested lobes and the first BSDF pdf is handed to the transport loop so
// its MIS weights stay exact.
float3 TraceIndirectLighting( Surface surface, float3 view, inout uint random, uint lobes, uint maxDepth ) {
    // Raster already supplies punctual direct lighting. Sample only emitters/sky
    // here, then hand the exact first-lobe PDF to the shared transport loop.
    if ( lobes == DIFFUSE && ( surface.mMetallic >= 1.0 || !any( surface.mBase > 0.0 ) ) ) {
        return float3( 0.0 );
    }

    float3 radiance = SampleDirectLighting( surface, view, random, lobes, false );
    BSDFSample sample = SampleBSDF( surface, view, random, lobes );
    if ( sample.mPDF > 0.0 && any( sample.mValue > 0.0 ) ) {
        PreviousVertex previous;
        previous.mPosition = surface.mPosition;
        previous.mBSDFPDF = sample.mPDF;
        previous.mLightCount = GetLightCount( false );

        radiance += TracePath( GetOffsetRayOrigin( surface, sample.mDirection ), sample.mDirection, random, maxDepth, false, previous ) * sample.mValue * saturate( dot( surface.mNormal, sample.mDirection ) ) / sample.mPDF;
    }

    return radiance;
}
