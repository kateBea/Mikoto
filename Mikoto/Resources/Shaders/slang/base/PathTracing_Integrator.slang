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
#include "PathTracing_Signals.slang"
#include "Restir_Surface.slang"
#include "PathTracing_RadianceCache.slang"
#if defined( MKT_PATH_GUIDING )
#include "PathGuiding.slang"
#endif

// The side of a surface a ray arrived on: its geometric normal turned towards the ray's origin.
float3 GetFacingGeometricNormal( Surface surface, float3 direction ) {
    return dot( surface.mGeometricNormal, direction ) > 0.0 ? -surface.mGeometricNormal : surface.mGeometricNormal;
}

// Draws the numbers SampleDirectLighting would, so later bounces keep their sampler dimensions.
void SkipDirectLighting( inout PathSampler random ) {
    random.Get1D();
    random.Get1D();
    random.Get2D();
}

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

// Shadow catcher ( Parameters.mShadowCatcher ): an infinite ground plane at height y, seen only by
// camera rays, that shows the background darkened by the shadows the scene casts on it, as product
// shots are composited:
//
//   L = L_background × min( L_lit / L_unoccluded, 1 )
//
// with L_lit one next-event estimate on a white diffuse plane and L_unoccluded the same light before
// its shadow ray ( gUnshadowedLight ), so the ratio is that light's visibility. The plane neither
// reflects nor blocks light for the rest of the scene.
// https://docs.blender.org/manual/en/latest/render/cycles/object_settings/object_data.html#shadow-catcher
static const float3 kShadowCatcherNormal = float3( 0.0, 1.0, 0.0 );
static const float kShadowCatcherPositionError = 1.0e-5;

bool HitsShadowCatcher( float3 origin, float3 direction, bool hasSurface, float surfaceDistance, out float distance ) {
    distance = 0.0;
    if ( Parameters.mShadowCatcher.x == 0.0 || direction.y >= 0.0 ) {
        return false;
    }

    distance = ( Parameters.mShadowCatcher.y - origin.y ) / direction.y;
    return distance > 0.0 && ( !hasSurface || distance < surfaceDistance );
}

SampledSpectrum EvaluateShadowCatcher( float3 position, float3 direction, inout PathSampler random, SampledWavelengths lambda, MediumStack media ) {
    Surface plane = ( Surface )0;
    plane.mPosition = position;
    plane.mPositionError = ( abs( position ) + 1.0 ) * kShadowCatcherPositionError;
    plane.mNormal = kShadowCatcherNormal;
    plane.mGeometricNormal = kShadowCatcherNormal;
    plane.mTangent = float3( 1.0, 0.0, 0.0 );
    plane.mIsFrontFace = true;
    plane.mAlpha = 1.0;
    plane.mModel = SurfaceModelOpenPbr;
    plane.mOpenPbr = MakeOpenPbrDefaults();
    plane.mOpenPbr.mBaseColor = float3( 1.0 );
    plane.mOpenPbr.mSpecularWeight = 0.0;
    plane.mIOR = plane.mOpenPbr.mSpecularIor;
    plane.mExteriorIor = 1.0;

    SampledSpectrum lit = SampleDirectLighting( plane, -direction, random, lambda, ALL_LOBES, true, media, true );
    float unoccluded = lambda.Average( gUnshadowedLight );
    float visibility = unoccluded > 0.0 ? saturate( lambda.Average( lit ) / unoccluded ) : 1.0;
    return lambda.Illuminant( EvaluateCameraBackground( direction, random ) ) * visibility;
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

// Steps of a camera path that met drawn hair: brows and eyes behind it may show through ( PathTracing_Drawn ).
static const uint kHairUnseen = 0;
static const uint kHairLookedThrough = 1;
static const uint kHairDecided = 2;

/** Whether the path goes on with what its ray met. False sends the same ray once more: past hair to look behind it, or
 *  back to the hair where nothing shows. */
bool LooksThroughHair( inout uint step, Surface surface, Hit hit, bool hasSurface, inout PathSampler random ) {
    if ( step == kHairUnseen ) {
        if ( !hasSurface || surface.mModel != SurfaceModelAnime || GetDrawnPart( surface ) != AnimePartHair ) {
            return true;
        }

        step = kHairLookedThrough;
        gHairDistance = hit.mDistance;
        return false;
    }

    if ( step == kHairDecided ) {
        return true;
    }

    bool isNear = hasSurface && hit.mDistance < gHairDistance + kAnimeHairGap;
    step = kHairDecided;
    gHairDistance = 0.0;
    return isNear && random.Get1D() < GetStrengthThroughHair( surface );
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

    // ReSTIR GI ( RestirGI_Comp ): the first surface's bounce, where it arrived and the light that came
    // back along it, which this path then leaves to the GI passes. The light is the radiance gathered
    // after the bounce over the throughput just after it.
    bool isRecordingRestirSample = false;
    bool hasRestirSample = false;
    float restirPdf = 0.0;
    float3 restirPosition = 0.0;
    float3 restirNormal = 0.0;
    SampledSpectrum restirThroughput = SampledSpectrum( 0.0 );
    SampledSpectrum radianceBeforeRestirSample = SampledSpectrum( 0.0 );

#if defined( MKT_HYBRID_SIGNALS )
    // Raster drew the first surface, and this path is its bounce.
    if ( gFirstBouncePdf > 0.0 ) {
        isRecordingRestirSample = true;
        restirPdf = gFirstBouncePdf;
        restirThroughput = SampledSpectrum( 1.0 );
    }
#endif

    // ReSTIR PT ( RestirPT_Comp ): the first surface's reflected bounce goes on only to the light it
    // reaches straight away ( its emitter or sky hit, weighted against next-event estimation as
    // always ); every vertex after belongs to the PT passes. Transmission and subsurface walks stay here.
    bool endsAtRestirPathVertex = false;

    // The radiance cache ( RadianceCache.slang ): an update path records its first surfaces, whose
    // reflected light is what the path gathers after each over the throughput that reached it.
    RadianceCacheFrame cacheFrame = ( RadianceCacheFrame )0;
    RadianceCachePath cachePath = ( RadianceCachePath )0;

    if ( gRadianceCacheMode != kRadianceCacheOff ) {
        cacheFrame = LoadRadianceCacheFrame( Parameters.mRadianceCache );
    }

#if defined( MKT_PATH_GUIDING )
    // Path guiding ( PathGuiding.slang ): reference paths draw rough bounces from a learned guide and
    // train it with the light that came back along each, unless this frame resets it.
    PathGuidingFrame guidingFrame = ( PathGuidingFrame )0;
    PathGuidingTraining guidingTraining = ( PathGuidingTraining )0;
    bool isGuided = false;

    if ( gPathGuiding && Parameters.mPathGuiding != 0 ) {
        guidingFrame = LoadPathGuidingFrame( Parameters.mPathGuiding );
        isGuided = guidingFrame.mReset == 0;
    }
#endif
    bool hasRoughBounce = false;

    // Drawn surfaces show their look as long as the path is what the eye sees.
    bool showsLook = !previous.mIsSpread;
    uint hairStep = kHairUnseen;

#if defined( MKT_SPLIT_SIGNALS )
    SignalSplitter signals = ( SignalSplitter )0;
#endif

    while ( true ) {
        // Intersection and medium segment: stop free flight at the nearest surface.
        // Find the surface first so medium sampling can stop at its boundary.
        Surface surface;
        Hit hit;

        bool hasSurfaceIntersection;
#if defined( MKT_KNOWN_FIRST_HIT )
        if ( gFirstHit.mIsKnown && depth == 0 && nullCrossings == 0 && hairStep != kHairLookedThrough ) {
            surface = gFirstHit.mSurface;
            hit = gFirstHit.mHit;
            hasSurfaceIntersection = gFirstHit.mHasSurface;
        }
        else
#endif
        {
            hasSurfaceIntersection = IntersectSurface( origin, direction, RAY_MAX_DISTANCE, random, surface, hit );
        }

        if ( kPathDrawn ) {
            gDrawnReach = 0.0;
        }

        if ( kPathBehindHair && isCameraPath && depth == 0 && nullCrossings == 0 && !LooksThroughHair( hairStep, surface, hit, hasSurfaceIntersection, random ) ) {
            continue;
        }

#if defined( MKT_SPLIT_SIGNALS )
        signals.RecordHitDistance( hasSurfaceIntersection ? min( hit.mDistance, kMaxDenoiserHitDistance ) : kMaxDenoiserHitDistance );
#endif

        float catcherDistance;
        if ( isCameraPath && depth == 0 && nullCrossings == 0 && HitsShadowCatcher( origin, direction, hasSurfaceIntersection, hit.mDistance, catcherDistance ) ) {
            radiance += throughput * EvaluateShadowCatcher( origin + direction * catcherDistance, direction, random, lambda, media );
            break;
        }
        if ( depth == 0 && nullCrossings == 0 ) {
            firstHitDistance = hasSurfaceIntersection ? min( hit.mDistance, kMaxDenoiserHitDistance ) : kMaxDenoiserHitDistance;
        }

        MediumState medium = GetMediumState( media, media.mCount );

        bool hasMediumScatteringEvent;
        float distance;
        SampledSpectrum mediumWeight;
        uint fogMedium = kInvalidVolumeIndex;

        if ( kPathVolumes && media.mCount == 0 && HasSceneMedia() ) {
            // Delta tracking takes a varying number of steps: they draw from a generator seeded by
            // two fixed sampler dimensions ( PBRT VolPathIntegrator::Li ).
            PcgRng tracking = MakeSegmentRng( random.Get1D(), random.Get1D() );
            SampledSpectrum fire;
            hasMediumScatteringEvent = SampleSceneFog( origin, direction, hasSurfaceIntersection ? hit.mDistance : RAY_MAX_DISTANCE, tracking, lambda, distance, mediumWeight, fire, fogMedium );
            radiance += throughput * fire;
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
        if ( kPathAtmosphere && HasAtmosphere() && media.mCount == 0 && ( hasSurfaceIntersection || hasMediumScatteringEvent ) ) {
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

        // The first bounce's point: the segment's media and air stay with this path, everything the
        // point returns goes to ReSTIR GI. A medium event there keeps the bounce in the path.
        if ( isRecordingRestirSample ) {
            isRecordingRestirSample = false;

            if ( !hasMediumScatteringEvent ) {
                hasRestirSample = true;
                restirPosition = hasSurfaceIntersection ? surface.mPosition : origin + direction * kRestirSkyDistance;
                restirNormal = hasSurfaceIntersection ? GetFacingGeometricNormal( surface, direction ) : -direction;
                radianceBeforeRestirSample = radiance;
            }
        }

        // The scattering vertex of this bounce is a medium event or the surface that was hit.
        // `surface` holds either, so the one scattering site below serves both.
        bool isMediumVertex = hasMediumScatteringEvent;
        bool shouldReceiveShadows = true;
        bool isLook = false;

        if ( isMediumVertex ) {
            // A medium event consumes one bounce and samples a phase function. ReSTIR PT's paths
            // cross no media: what scatters on the first bounce's segment is left out.
            if ( depth >= maxDepth || endsAtRestirPathVertex ) {
                break;
            }

            surface = ( Surface )0;
            surface.mModel = MATERIAL_MEDIUM;
            surface.mPosition = origin + distance * direction;
            surface.mAnisotropy = medium.mAnisotropy;

            if ( IsCloudMedium( fogMedium ) ) {
                CloudsFrameData clouds = GetSceneClouds();
                CloudRecord cloud = LoadCloud( clouds, GetCloudMediumIndex( fogMedium ) );
                SetCloudPhase( clouds, cloud, surface );
                shouldReceiveShadows = HasCloudFlag( cloud, kCloudReceivesShadows );
            }
            else if ( fogMedium != kInvalidVolumeIndex ) {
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
                float weight = previous.mSkipsLight ? 0.0 : previous.mBSDFPDF > 0.0 && previous.mLightCount > 0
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
                float weight = previous.mSkipsLight ? 0.0 : previous.mBSDFPDF > 0.0 && previous.mLightCount > 0
                                   ? PowerHeuristic( previous.mBSDFPDF, GetEmitterSamplingPDF( hit.mTriangle, surface, previous.mPosition, previous.mNormal, previous.mLightCount ) )
                                   : 1.0;
                radiance += throughput * lambda.Illuminant( GetSurfaceEmission( surface, -direction ) ) * weight;
            }

            if ( endsAtRestirPathVertex ) {
                break;
            }

            isLook = kPathDrawn && showsLook && gRadianceCacheMode != kRadianceCacheUpdate && IsDrawnModel( surface.mModel );

            // The radiance cache stands in for the rest of the path: after the first bounce ( raster has
            // made it already ), on an update path past the surfaces it records. Only where the bounce
            // that arrived here covers a voxel, so the cache's blocks never show.
            bool mayEndInCache = gRadianceCacheMode == kRadianceCacheQuery ? depth > 0 || !isCameraPath
                                                                           : gRadianceCacheMode == kRadianceCacheUpdate && cachePath.mCount == kRadianceCacheUpdateVertices;

            if ( mayEndInCache && !isLook && CoversRadianceCacheVoxel( cacheFrame, surface.mPosition, hit.mDistance, previous.mBSDFPDF ) ) {
                float3 cached;
                float3 facing = GetFacingGeometricNormal( surface, direction );
                float3 position = JitterRadianceCachePosition( cacheFrame, surface.mPosition, facing, float3( random.Get2D(), random.Get1D() ) );

                if ( LookupRadianceCache( cacheFrame, position, facing, cached ) ) {
                    radiance += throughput * lambda.Illuminant( cached );
                    break;
                }
            }

            // A terminal ray still sees emission, but does not create another scattering event.
            if ( depth >= maxDepth || surface.mIsEmissionOnly ) {
                break;
            }

            // An update path's surface: what the path gathers from here on is its reflected light.
            if ( gRadianceCacheMode == kRadianceCacheUpdate && cachePath.mCount < kRadianceCacheUpdateVertices ) {
                uint slot = InsertRadianceCacheSlot( cacheFrame, surface.mPosition, GetFacingGeometricNormal( surface, direction ) );

                if ( slot != kHashGridInvalid ) {
                    cachePath.mSlots[cachePath.mCount] = slot;
                    cachePath.mThroughput[cachePath.mCount] = throughput;
                    cachePath.mRadianceBefore[cachePath.mCount] = radiance;
                    ++cachePath.mCount;
                }
            }

            // A dispersive dielectric refracts each wavelength differently: the index follows the
            // hero wavelength. Only a refraction splits the lanes' directions, so the other lanes
            // end there ( after sampling, below ), as PBRT's TerminateSecondary ( 4.5.4 ) does; a
            // reflection keeps all four, its direction being the same at every wavelength.
            if ( lambda.IsSpectral() && IsSurfaceDispersive( surface ) ) {
                surface.mIOR = GetDispersiveIor( surface.mIOR, surface.mOpenPbr.mDispersionScale, surface.mOpenPbr.mAbbeNumber, lambda.mLambda.x );
            }

            // Path regularization ( Kaplanyan and Dachsbacher 2013 ): with caustics off, a vertex after a
            // rough bounce is at least as rough as the floor, so light paths through glass and mirrors
            // become reachable by light sampling instead of rare BSDF hits. Biased; it trades caustics
            // and their fireflies for noise-free indirect light.
            // https://cg.ivd.kit.edu/publications/p2013/PSR_Kaplanyan_2013/PSR_Kaplanyan_2013.pdf
            float regularization = Parameters.mSampling.w;
            if ( hasRoughBounce && regularization > 0.0 ) {
                surface.mOpenPbr.mSpecularRoughness = max( surface.mOpenPbr.mSpecularRoughness, regularization );
                surface.mOpenPbr.mCoatRoughness = max( surface.mOpenPbr.mCoatRoughness, regularization );
            }

            // The medium on the surface's outward side: the one the ray travels in when it arrives at
            // a front face, the one beyond the object it leaves otherwise.
            if ( media.mCount != 0 ) {
                surface.mExteriorIor = GetMediumState( media, surface.mIsFrontFace ? media.mCount : media.mCount - 1 ).mIOR;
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

        // ReSTIR ( Restir_Comp ) records the first surface of the path it was asked about. With ReSTIR DI
        // that vertex skips next-event estimation and its BSDF bounce adds no emitter or sky light,
        // which ReSTIR has counted ( mSkipsLight ); with ReSTIR GI its bounce is recorded below.
        // A look isn't resampled: its suns are exact, and its other light has no lobes that ReSTIR knows.
        bool isRestirVertex = gWritesRestirSurface && depth == 0 && !isMediumVertex && !isLook;
        uint restirFlags = isRestirVertex ? LoadRestirFrame().mFlags : 0u;
        bool hasSkippedDirectLighting = false;

        if ( isRestirVertex ) {
            StoreRestirSurface( gRestirPixel, surface, hit, view );
            gWritesRestirSurface = false;
        }

        if ( kPathDrawn ) {
            EndDrawnLook();

            if ( isLook ) {
                BeginDrawnLook( surface, hit, view );
            }

            // The part of its light that is its own, and how much brighter than its texture it is drawn.
            if ( isLook && IsAnimeLook() ) {
                radiance += throughput * lambda.Illuminant( gLook.mAlbedo * ( Parameters.mUnlitLight * gLook.mAnime.mOwnLight * gLook.mAnime.mBrightness ) );
                throughput *= ( 1.0 - gLook.mAnime.mOwnLight ) * gLook.mAnime.mBrightness;
            }
        }

        // The look is lit by every sun, one after the other, and then by one other light.
        uint suns = isLook ? GetSceneData().mDirectionalLightCount : 0u;

#if defined( MKT_SPLIT_SIGNALS )
        // Everything gathered so far is left as it is; what this vertex scatters is what gets filtered.
        bool isSignalVertex = signals.BeginVertex( surface, isMediumVertex, radiance );
#endif

#if defined( MKT_PATH_GUIDING )
        if ( isGuided && !isLook && IsPathGuidingSurface( surface ) ) {
            BeginPathGuide( guidingFrame, surface.mPosition, GetFacingGeometricNormal( surface, direction ) );
        }
#endif

        while ( true ) {
            hasSkippedDirectLighting = isRestirVertex && !isSubsurfaceExit && ( restirFlags & kRestirDirect ) != 0;

            if ( hasSkippedDirectLighting ) {
                SkipDirectLighting( random );
            }
            else {
                for ( uint light = 0; light <= suns; ++light ) {
                    bool isSun = light < suns;
                    PathSampler numbers = random;

                    if ( kPathDrawn ) {
                        gLook.mIsAtSun = isSun;
                        gLook.mSun = light;
                    }

                    SampledSpectrum direct = throughput * SampleDirectLighting( surface, view, numbers, lambda, ALL_LOBES, true, media, shouldReceiveShadows );
                    radiance += direct;
#if defined( MKT_SPLIT_SIGNALS )
                    // A sun on a look has no noise, and its edge must not be filtered.
                    if ( isSignalVertex && isSun ) {
                        signals.mBase += direct;
                    }
                    else if ( isSignalVertex && !isSubsurfaceExit ) {
                        signals.mDiffuse += direct * gDirectDiffuseShare;
                    }
#endif
                    // Suns draw no numbers of the path's.
                    if ( !isSun ) {
                        random = numbers;
                    }
                }
            }

            sample = SampleBSDF( surface, view, random, lambda );

#if defined( MKT_SPLIT_SIGNALS )
            if ( isSignalVertex && !isSubsurfaceExit ) {
                signals.BeginBounce( GetDiffuseShare( surface, view, sample.mDirection, lambda, sample.mValue ), radiance );
            }
#endif

#if defined( MKT_PATH_GUIDING )
            if ( gPathGuide.mActive ) {
                sample = GuideScatteringSample( surface, view, sample, random, lambda );
            }
#endif

            if ( sample.mPDF <= 0.0 || !any( sample.mValue > 0.0 ) ) {
                isPathAlive = false;
                break;
            }

            throughput *= sample.mValue * GetScatteringCosine( surface, sample.mDirection ) / sample.mPDF;

#if defined( MKT_PATH_GUIDING )
            RecordPathGuidingBounce( guidingTraining, sample, throughput, radiance );
#endif

            if ( !kPathSubsurface || isMediumVertex || isSubsurfaceExit || !sample.mIsSubsurface ) {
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

#if defined( MKT_PATH_GUIDING )
        EndPathGuide();
#endif

        if ( !isPathAlive ) {
            break;
        }

#if defined( MKT_SPLIT_SIGNALS )
        signals.EndVertex( sample.mIsTransmitted, radiance );
#endif

        // ReSTIR GI takes the first surface's rough reflections; smooth surfaces, transmission and
        // subsurface walks keep their own bounce.
        bool isNearMirror = surface.mOpenPbr.mSpecularRoughness < kRestirGiMinimumRoughness;
        if ( isRestirVertex && ( restirFlags & kRestirIndirect ) != 0 && !isSubsurfaceExit && !sample.mIsDelta && !sample.mIsTransmitted &&
             !sample.mIsSubsurface && !isNearMirror ) {
            isRecordingRestirSample = true;
            restirThroughput = throughput;
            restirPdf = sample.mPDF;
        }

        // A mirror may show a drawn surface, whose look only this path knows ( GenerateRestirPtPath leaves it to it ).
        bool isKeptMirror = kPathDrawn && sample.mIsDelta;
        if ( isRestirVertex && ( restirFlags & kRestirPath ) != 0 && !isSubsurfaceExit && !sample.mIsTransmitted && !sample.mIsSubsurface && !isKeptMirror ) {
            endsAtRestirPathVertex = true;
        }

        hasRoughBounce = hasRoughBounce || ( !isMediumVertex && !sample.mIsDelta );

        // Transmission may change the active medium. Update that state before offsetting and
        // continuing the ray.
        if ( isSubsurfaceExit ) {
            etaScale /= surface.mIOR * surface.mIOR;
        }
        else if ( !isMediumVertex && sample.mIsTransmitted ) {
            etaScale *= sample.mEta * sample.mEta;

            // The refraction followed the hero wavelength: the other lanes drop, and the hero's
            // estimate stands for all four.
            if ( hasSurfaceIntersection && lambda.IsSpectral() && IsSurfaceDispersive( surface ) && !isDispersed ) {
                throughput *= SampledSpectrum( float( kSpectrumSamples ), 0.0, 0.0, 0.0 );
                isDispersed = true;
            }

            // A thin-walled slab has no interior; a solid transmissive object's interior is a medium.
            if ( IsTransmissiveVolume( surface ) ) {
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
        previous.mSkipsLight = hasSkippedDirectLighting && !sample.mIsDelta;
        showsLook = showsLook && !isMediumVertex && !isLook && IsSeenThrough( previous.mBSDFPDF );

        // A medium vertex continues from where it scattered, a surface from just off its side.
        origin = isMediumVertex ? surface.mPosition : GetOffsetRayOrigin( surface, sample.mDirection );

        if ( kPathDrawn ) {
            gDrawnReach = GetDrawnReach();
        }

        direction = sample.mDirection;
    }

#if defined( MKT_PATH_GUIDING )
    if ( isGuided ) {
        FinishPathGuidingTraining( guidingFrame, guidingTraining, radiance, lambda );
    }
#endif

    if ( gRadianceCacheMode == kRadianceCacheUpdate ) {
        [unroll]
        for ( uint vertex = 0; vertex < kRadianceCacheUpdateVertices; ++vertex ) {
            if ( vertex < cachePath.mCount ) {
                SampledSpectrum gathered = radiance - cachePath.mRadianceBefore[vertex];
                SampledSpectrum reflected = select( cachePath.mThroughput[vertex] > 0.0, gathered / max( cachePath.mThroughput[vertex], 1e-20 ), 0.0 );
                AddRadianceCacheSample( cacheFrame, cachePath.mSlots[vertex], lambda.ToRgb( reflected ), min( vertex, kRadianceCacheMaxRank ) );
            }
        }
    }

    if ( hasRestirSample ) {
        SampledSpectrum returned = radiance - radianceBeforeRestirSample;
        SampledSpectrum incoming = select( restirThroughput > 0.0, returned / max( restirThroughput, 1e-20 ), 0.0 );
        StoreRestirGiSample( gRestirPixel, restirPosition, restirNormal, lambda.ToRgb( incoming ), restirPdf );
        radiance = radianceBeforeRestirSample;
    }

#if defined( MKT_SPLIT_SIGNALS )
    gPathSignals = signals.Finish( radiance, lambda );
#endif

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
    if ( lobes == DIFFUSE && ( surface.mOpenPbr.mMetalness >= 1.0 || !any( surface.mOpenPbr.mBaseColor * surface.mOpenPbr.mBaseWeight > 0.0 ) ) ) {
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
