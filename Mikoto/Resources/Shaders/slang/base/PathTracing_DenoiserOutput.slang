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

// The frame every denoiser works on ( DenoiserModule ): one noisy picture, and one set of guides that says
// which surface each pixel shows, where it was last frame and how far its reflection went. The guides
// come from the same camera ray as the light.
//
// Path tracing writes the whole picture. Hybrid lighting writes the indirect light over raster shading,
// which may cover fewer pixels ( PathTracing_Hybrid ).

#pragma once

#include "PathTracing_RayGenCommon.slang"
#include "SparsePaths.slang"

// Copyright (c) 2023-2026 NVIDIA CORPORATION. All rights reserved.
// SPDX-License-Identifier: Apache-2.0
// Homogeneous reprojection adapted from:
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/8c0ef8357b19acd05f5ae988a6c9cb912f39909b/shaders/dlss_util.h

// Mirrors DenoiserRayData ( Denoiser.hh ). An image index of zero leaves that part out.
struct DenoiserRayData {
    float4x4 mViewProjection;
    float4x4 mPreviousViewProjection;
    float4 mViewDepth;        // dot( it, position ) is the distance along the view axis
    float4 mPreviousViewDepth;
    uint4 mSignalImages;      // color, diffuse light, specular light, unfiltered light
    uint4 mGuideImages;       // diffuse albedo, specular albedo, normal and roughness, depth
    uint4 mMotionImages;      // motion, specular hit distance, change of light
    float4 mJitter;           // where in the pixel rays go through; z nonzero with a last frame
    uint4 mOptions;           // x nonzero looks through clear surfaces; y which pixels go without a path ( SparsePaths )
    uint64_t mPreviousPositions;
    uint64_t mLightProbes;    // DenoiserLightChange_Comp's records, or zero
    uint2 mSize;              // of the images
    uint mFrameIndex;
    uint mHasLightProbes;     // zero while the records hold nothing
};

DenoiserRayData GetDenoiserRayData() {
    return LoadBufferValue<DenoiserRayData>( Parameters.mDenoiser, 0 );
}

// The largest light an image of half floats keeps.
static const float kMaxSignal = 65000.0;
// Where nothing was hit; also how far a reflection of the sky goes.
static const float kGuideSkyDepth = 1000000.0;
static const float kGuideSkyHitDistance = 65504.0;
static const float kGuideMirrorRoughness = 0.5;
static const uint kGuideMaxClearLayers = 8;
static const float kGuideClearTransmittance = 0.9;
// Salt of the fixed stream the guides draw from: they must not flicker.
static const uint kGuideSeedSalt = 0x27d4eb2fu;

float GetGuideDepth( float4 viewDepth, float3 position ) {
    return dot( viewDepth, float4( position, 1.0 ) );
}

/** To the last frame: pixels of the images in xy, and how much farther away it was in z. */
float3 GetGuideMotion( DenoiserRayData data, float4 position, float4 previousPosition ) {
    float4 current = mul( data.mViewProjection, position );
    float4 previous = mul( data.mPreviousViewProjection, previousPosition );

    if ( data.mJitter.z == 0.0 || current.w <= 0.0 || previous.w <= 0.0 ) {
        return 0.0;
    }

    // Pixels start at the top left, and NDC y points up.
    float2 pixels = ( previous.xy / previous.w - current.xy / current.w ) * float2( 0.5, -0.5 ) * float2( data.mSize );
    float change = position.w == 0.0 ? 0.0 : dot( data.mPreviousViewDepth, previousPosition ) - dot( data.mViewDepth, position );
    return float3( pixels, change );
}

float3 GetPreviousPosition( DenoiserRayData data, Hit hit ) {
    return GetPreviousHitPosition( data.mPreviousPositions, hit.mInstance, hit.mTriangle, hit.mBarycentrics );
}

struct Guides {
    float3 mDiffuseAlbedo;
    float3 mSpecularAlbedo;
    float3 mNormal;
    float mRoughness;
    float mDepth;
    float3 mMotion;
    float mSpecularHitDistance;
};

void StoreGuides( uint2 pixel, DenoiserRayData data, Guides guides ) {
    RayImages[data.mGuideImages.x][pixel] = float4( guides.mDiffuseAlbedo, 1.0 );
    RayImages[data.mGuideImages.y][pixel] = float4( guides.mSpecularAlbedo, 1.0 );
    RayImages[data.mGuideImages.z][pixel] = float4( guides.mNormal, guides.mRoughness );
    RayImages[data.mGuideImages.w][pixel] = float4( guides.mDepth, 0.0, 0.0, 0.0 );
    RayImages[data.mMotionImages.x][pixel] = float4( guides.mMotion, 0.0 );
    RayImages[data.mMotionImages.y][pixel] = float4( guides.mSpecularHitDistance, 0.0, 0.0, 0.0 );
}

Guides GetSkyGuides( DenoiserRayData data, float3 direction ) {
    Guides guides = ( Guides )0;
    guides.mNormal = float3( 0.0, 0.0, 1.0 );
    guides.mRoughness = 1.0;
    guides.mDepth = kGuideSkyDepth;

    // The sky is infinitely far away: w = 0 leaves the camera's movement out. An orthographic view's
    // parallel rays never meet a point of it.
    if ( Parameters.mCamera.w == 0.0 ) {
        guides.mMotion = GetGuideMotion( data, float4( direction, 0.0 ), float4( direction, 0.0 ) );
    }

    return guides;
}

/** What a pixel shows through flat mirrors and clear glass. */
struct SeenSurface {
    Surface mSurface;
    float3 mPosition;        // as if it stood straight ahead, as far behind as the ray went
    float3 mPreviousPosition;
    float3 mNormal;          // turned with the mirror image
    float3 mReflectance;     // what the surfaces in front leave of its color
    float3 mFrontReflection; // what glass in front reflects itself
};

bool FindSeenSurface( DenoiserRayData data, Surface first, float3 cameraDirection, inout PathSampler random, out SeenSurface seen ) {
    seen = ( SeenSurface )0;

    if ( data.mOptions.x == 0 || GetClearSurfaceKind( first ) == kSurfaceWithLook ) {
        return false;
    }

    Surface surface = first;
    float3 direction = cameraDirection;
    float pathLength = 0.0;
    float3 reflectance = 1.0;
    float3 transmittance = 1.0;
    // Turns directions of the mirrored world back into the one the camera seems to look at.
    float3x3 unmirror = float3x3( 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0 );
    MediumStack media = LoadCameraMedia();
    uint depth = 0;

    for ( uint layer = 0; layer < kGuideMaxClearLayers; ++layer ) {
        // Paths end after so many bounces: a surface they never reach must not lend its color.
        if ( !IsNullMediumBoundary( surface, media ) && ++depth >= Parameters.mFrame.z ) {
            return false;
        }

        float3 diffuse;
        float3 specular;
        GetSurfaceGuideAlbedos( surface, dot( surface.mNormal, -direction ), diffuse, specular );

        if ( GetClearSurfaceKind( surface ) == kFlatMirror ) {
            float3 normal = surface.mNormal;
            float3x3 mirror = float3x3( 1.0 - 2.0 * normal.x * normal.x, -2.0 * normal.x * normal.y, -2.0 * normal.x * normal.z,
                -2.0 * normal.y * normal.x, 1.0 - 2.0 * normal.y * normal.y, -2.0 * normal.y * normal.z,
                -2.0 * normal.z * normal.x, -2.0 * normal.z * normal.y, 1.0 - 2.0 * normal.z * normal.z );
            unmirror = mul( unmirror, mirror );
            direction = reflect( direction, normal );
            reflectance *= specular;
        }
        else if ( surface.mOpenPbr.mThinWalled ) {
            // A thin pane tints and does not bend.
            transmittance *= surface.mOpenPbr.mTransmissionColor;
        }
        else {
            uint outsideDepth = surface.mIsFrontFace ? media.mCount : ( media.mCount > 1 ? media.mCount - 1 : 0 );
            float relativeIOR = surface.mIOR / GetMediumState( media, outsideDepth ).mIOR;
            float eta = surface.mIsFrontFace ? relativeIOR : 1.0 / relativeIOR;
            float3 transmitted;
            float etap;

            if ( Refract( -direction, surface.mNormal, eta, etap, transmitted ) ) {
                direction = transmitted;

                if ( !CrossMediumBoundary( media, surface ) ) {
                    return false;
                }
            }
            else {
                // Total reflection stays inside.
                direction = reflect( direction, surface.mNormal );
            }
        }

        if ( layer == 0 && GetClearSurfaceKind( surface ) == kClearGlass ) {
            seen.mFrontReflection = specular;
        }

        Surface next;
        Hit hit;

        if ( !IntersectSurface( GetOffsetRayOrigin( surface, direction ), direction, RAY_MAX_DISTANCE, random, next, hit, false, false, true ) ) {
            return false;
        }

        float segmentLength = length( next.mPosition - surface.mPosition );
        pathLength += segmentLength;
        transmittance *= exp( -GetMediumState( media, media.mCount ).mAbsorption * segmentLength );

        // Strongly colored glass is no longer clear.
        if ( min( transmittance.x, min( transmittance.y, transmittance.z ) ) < kGuideClearTransmittance ) {
            return false;
        }

        if ( GetClearSurfaceKind( next ) != kSurfaceWithLook ) {
            surface = next;
            continue;
        }

        if ( next.mModel == MATERIAL_MEDIUM || any( next.mScattering > 0.0 ) ) {
            return false;
        }

        seen.mSurface = next;
        seen.mPosition = first.mPosition + cameraDirection * pathLength;
        seen.mPreviousPosition = seen.mPosition + mul( unmirror, GetPreviousPosition( data, hit ) - next.mPosition );
        seen.mNormal = normalize( mul( unmirror, next.mNormal ) );
        seen.mReflectance = reflectance * transmittance;
        return true;
    }

    return false;
}

// How far a mirror ray goes from a smooth surface: its reflection slides over it like something that
// far behind. Rough surfaces blur theirs, so they have none.
float GetMirrorDistance( Surface surface, float3 direction, inout PathSampler random ) {
    if ( surface.mOpenPbr.mSpecularRoughness > kGuideMirrorRoughness ) {
        return 0.0;
    }

    float3 mirrored = reflect( direction, surface.mNormal );
    if ( dot( mirrored, surface.mGeometricNormal ) <= 0.0 ) {
        return 0.0;
    }

    Surface reflected;
    Hit hit;
    bool isHit = IntersectSurface( GetOffsetRayOrigin( surface, mirrored ), mirrored, RAY_MAX_DISTANCE, random, reflected, hit, false, false, true );
    return isHit ? min( hit.mDistance, kGuideSkyHitDistance ) : kGuideSkyHitDistance;
}

Guides GetSurfaceGuides( DenoiserRayData data, Surface surface, Hit hit, float3 direction, bool hasReflections, inout PathSampler random ) {
    Guides guides = ( Guides )0;
    GetSurfaceGuideAlbedos( surface, dot( surface.mNormal, -direction ), guides.mDiffuseAlbedo, guides.mSpecularAlbedo );
    guides.mNormal = surface.mNormal;
    guides.mRoughness = surface.mOpenPbr.mSpecularRoughness;
    float3 position = surface.mPosition;
    float3 previousPosition = GetPreviousPosition( data, hit );

    if ( hasReflections ) {
        SeenSurface seen;

        if ( FindSeenSurface( data, surface, direction, random, seen ) ) {
            float3 diffuse;
            float3 specular;
            GetSurfaceGuideAlbedos( seen.mSurface, dot( seen.mNormal, -direction ), diffuse, specular );
            float3 passed = seen.mReflectance * ( 1.0 - seen.mFrontReflection );
            guides.mDiffuseAlbedo = diffuse * passed;
            guides.mSpecularAlbedo = saturate( specular * passed + seen.mFrontReflection );
            guides.mNormal = seen.mNormal;
            guides.mRoughness = seen.mSurface.mOpenPbr.mSpecularRoughness;
            position = seen.mPosition;
            previousPosition = seen.mPreviousPosition;
        }
        else {
            guides.mSpecularHitDistance = GetMirrorDistance( surface, direction, random );
        }
    }

    guides.mDepth = GetGuideDepth( data.mViewDepth, position );
    guides.mMotion = GetGuideMotion( data, float4( position, 1.0 ), float4( previousPosition, 1.0 ) );
    return guides;
}

/** A frame's light in parts, summed over its samples. */
struct FrameSignals {
    float3 mColor;
    float3 mDiffuse;
    float3 mBase;
    float mDiffuseDistance;
    float mSpecularDistance;
    uint mDiffuseHits;

    [mutating] void AddDiffuseDistance( float distance ) {
        if ( distance > 0.0 ) {
            mDiffuseDistance += distance;
            ++mDiffuseHits;
        }
    }

    // The nearest reflection moves the most like the surface, so it counts.
    [mutating] void AddSpecularDistance( float distance ) {
        if ( distance > 0.0 ) {
            mSpecularDistance = mSpecularDistance > 0.0 ? min( mSpecularDistance, distance ) : distance;
        }
    }
};

/** isFiltered false keeps a pixel's light as it is: strands finer than a pixel have no surface to go by. */
void StoreSignals( uint2 pixel, DenoiserRayData data, FrameSignals signals, uint samples, bool isFiltered ) {
    float weight = 1.0 / float( max( samples, 1u ) );
    float3 color = clamp( signals.mColor * weight, 0.0, kMaxSignal );
    RayImages[data.mSignalImages.x][pixel] = float4( color, 1.0 );

    if ( data.mSignalImages.y == 0 ) {
        return;
    }

    float3 diffuse = isFiltered ? clamp( signals.mDiffuse * weight, 0.0, kMaxSignal ) : float3( 0.0 );
    float3 base = isFiltered ? clamp( signals.mBase * weight, 0.0, kMaxSignal ) : color;
    float3 specular = isFiltered ? max( color - diffuse - base, 0.0 ) : float3( 0.0 );
    RayImages[data.mSignalImages.y][pixel] = float4( diffuse, signals.mDiffuseDistance / float( max( signals.mDiffuseHits, 1u ) ) );
    RayImages[data.mSignalImages.z][pixel] = float4( specular, signals.mSpecularDistance );
    RayImages[data.mSignalImages.w][pixel] = float4( base, isFiltered ? 1.0 : 0.0 );
}

#if defined( MKT_KNOWN_FIRST_HIT )
/** Leaves a pixel to SparsePathsFill_Comp. */
void StoreGap( uint2 pixel, DenoiserRayData data ) {
    RayImages[data.mSignalImages.x][pixel] = float4( 0.0, 0.0, 0.0, kSparseGap );

    if ( data.mSignalImages.y != 0 ) {
        RayImages[data.mSignalImages.y][pixel] = 0.0;
        RayImages[data.mSignalImages.z][pixel] = 0.0;
        RayImages[data.mSignalImages.w][pixel] = 0.0;
    }
}

static const float kSparseLeastRoughness = 0.3;// smoother ones show a reflection, which neighbors don't share

/** Whether a surface's light is about that of its neighbors, but for its colors. */
bool HasSharedLight( Surface surface ) {
    return surface.mModel != MATERIAL_HAIR && surface.mModel != MATERIAL_MEDIUM && !( kPathDrawn && IsDrawnModel( surface.mModel ) ) && !surface.mIsEmissionOnly && !any( surface.mEmission > 0.0 ) &&
           surface.mOpenPbr.mTransmissionWeight == 0.0 && surface.mOpenPbr.mSpecularRoughness >= kSparseLeastRoughness;
}

void RenderPathFrame( uint2 pixel ) {
    DenoiserRayData data = GetDenoiserRayData();
    float3 origin;
    float3 direction;
    GenerateCameraRay( pixel, kPixelCenter + data.mJitter.xy, origin, direction );

    PathSampler guideRandom = StartPathSampler( pixel, 0, kGuideSeedSalt );
    gHasPassedTranslucency = false;
    gFirstHit.mHasSurface = IntersectSurface( origin, direction, RAY_MAX_DISTANCE, guideRandom, gFirstHit.mSurface, gFirstHit.mHit, false, false, true );

    // One sample through a pinhole goes the very way the guides' ray went.
    uint samples = max( Parameters.mFrame.y, 1u );
    ThinLens lens = GetViewEffects().mLens;
    gFirstHit.mIsKnown = samples == 1 && lens.IsPinhole() && !gHasPassedTranslucency;

    bool isFiltered = true;
    bool hasSharedLight = false;
    float2 motion = 0.0;

    if ( gFirstHit.mHasSurface ) {
        isFiltered = gFirstHit.mSurface.mModel != MATERIAL_HAIR;
        hasSharedLight = HasSharedLight( gFirstHit.mSurface );
        Guides guides = GetSurfaceGuides( data, gFirstHit.mSurface, gFirstHit.mHit, direction, true, guideRandom );
        motion = guides.mMotion.xy;
        StoreGuides( pixel, data, guides );
    }
    else {
        StoreGuides( pixel, data, GetSkyGuides( data, direction ) );
    }

    // With ReSTIR the first camera sample's first surface is recorded, and the light ReSTIR resamples there is
    // added after ( Restir_Passes ); a pixel left without one stays invalid.
    gRestirPixel = pixel;

    if ( Parameters.mRestir != 0 ) {
        ClearRestirSurface( pixel );
    }

    if ( hasSharedLight && gFirstHit.mIsKnown && IsSparseTurn( data.mOptions.y, pixel, data.mFrameIndex ) ) {
        // Resampled light needs something to resample: without a last frame the pixel gets its path.
        if ( Parameters.mRestir == 0 ) {
            StoreGap( pixel, data );
            return;
        }

        RestirFrame restir = LoadRestirFrame();

        if ( HasRestirHistory( restir, pixel, motion, gFirstHit.mSurface, gFirstHit.mHit ) ) {
            StoreRestirSurfaceWithoutPath( pixel, gFirstHit.mSurface, gFirstHit.mHit, -direction );
            StoreGap( pixel, data );
            return;
        }
    }

    gRadianceCacheMode = GetFrameRadianceCacheMode();
#if defined( MKT_SPLIT_SIGNALS )
    gFollowsClearSurfaces = data.mOptions.x != 0;
#endif

    FrameSignals signals = ( FrameSignals )0;

    for ( uint sample = 0; sample < samples; ++sample ) {
        gWritesRestirSurface = Parameters.mRestir != 0 && sample == 0;
        PathSampler random = StartPathSampler( pixel, GetFrameSampleBase() + sample );
        SampledWavelengths lambda = StartWavelengths( random );
        float2 offset = kPixelCenter + data.mJitter.xy;

        if ( samples > 1 ) {
            offset += random.Get2D() - 0.5;
        }

        float3 sampleOrigin;
        float3 sampleDirection;
        GenerateCameraRay( pixel, offset, sampleOrigin, sampleDirection );

        if ( !lens.IsPinhole() ) {
            ApplyDepthOfField( lens, random.Get2D(), sampleOrigin, sampleDirection );
        }

        signals.mColor += lambda.ToRgb( TracePath( sampleOrigin, sampleDirection, random, Parameters.mFrame.z, true, ( PreviousVertex )0, lambda ) );
#if defined( MKT_SPLIT_SIGNALS )
        signals.mDiffuse += gPathSignals.mDiffuse;
        signals.mBase += gPathSignals.mBase;
        signals.AddDiffuseDistance( gPathSignals.mDiffuseDistance );
        signals.AddSpecularDistance( gPathSignals.mSpecularDistance );
#endif
    }

    StoreSignals( pixel, data, signals, samples, isFiltered );

    if ( data.mOptions.y != kSparseNone && gFirstHit.mHasSurface && !hasSharedLight ) {
        RayImages[data.mSignalImages.x][pixel].a = kSparseOwnLight;
    }
}
#endif

#if defined( MKT_HYBRID_SIGNALS )
#include "PathTracing_Pixel.slang"

static const uint kLobeSelectionSalt = 0x68bc21ebu;
static const float kMinLobeChance = 0.25;
static const float kMaxLobeChance = 0.75;
static const uint kBayerPeriod = 2u;

// Neighbors take turns between diffuse and specular, so every 3 x 3 pixels have both.
float GetLobeSelector( uint2 pixel, uint sample ) {
    uint index = ( pixel.x & ( kBayerPeriod - 1u ) ) * kBayerPeriod + ( ( pixel.y & ( kBayerPeriod - 1u ) ) ^ ( pixel.x & ( kBayerPeriod - 1u ) ) );
    float turn = HashToUnitFloat( Parameters.mFrame.x ^ kLobeSelectionSalt );
    return frac( ( float( index ) + 0.5 ) / float( kBayerPeriod * kBayerPeriod ) + turn + float( sample ) * 0.5 );
}

// How far away a lamp's light counts as coming from, for a denoiser that blurs near things less.
static const float kLampSignalDistance = 1.0;

/** Indirect light where raster drew a surface: one ray per sample, diffuse or specular, weighted by its
 *  chance, that ends in the radiance cache where it can. ReSTIR GI takes the light of the first diffuse one and
 *  spreads it over neighbors and frames ( Restir_Comp ), and so the light of lamps, where they are sampled. Else
 *  direct light has a ray for each lamp and an average of its own. */
void RenderHybridFrame( uint2 pixel ) {
    DenoiserRayData data = GetDenoiserRayData();
    PathSampler random = StartPathSampler( pixel, GetFrameSampleBase() );
    float3 origin;
    float3 direction;
    GenerateCameraRay( pixel, kPixelCenter, origin, direction );

    Surface surface;
    Hit hit;
    bool hasSurface = IntersectFirstSurface( pixel, origin, direction, random, surface, hit );

    // Raster lights the anime look's suns and lamps itself, and wants the light around it from here.
    bool isLook = kPathDrawn && hasSurface && surface.mModel == SurfaceModelAnime;
    if ( isLook ) {
        BeginDrawnLook( surface, hit, -direction );
    }

    DrawnLook look = gLook;
    float3 direct = hasSurface && Parameters.mOptions.y != 0 ? SampleHybridDirectLighting( surface, -direction, random ) : float3( 0.0 );
    RayImages[Parameters.mOutput][pixel] = ResolveHybridDirectHistory( pixel, direct, hasSurface );
    WriteUpscaleGuides( pixel, hasSurface, surface, -direction );

    if ( !IsIndirectPixel( pixel ) ) {
        return;
    }

    uint2 target = GetIndirectPixel( pixel );
    PathSampler guideRandom = StartPathSampler( pixel, 0, kGuideSeedSalt );
    bool hasDiffuse = ( Parameters.mOptions.z & kHybridGiOption ) != 0;
    bool hasSpecular = ( Parameters.mOptions.z & kHybridReflectionsOption ) != 0;
    FrameSignals signals = ( FrameSignals )0;
    gRestirPixel = target;
    gRadianceCacheMode = GetFrameRadianceCacheMode();

    if ( Parameters.mRestir != 0 ) {
        ClearRestirSurface( target );
    }

    bool hasSampledLamps = Parameters.mRestir != 0 && ( LoadRestirFrame().mFlags & kRestirDirect ) != 0;

    if ( !hasSurface || !( hasDiffuse || hasSpecular || hasSampledLamps ) ) {
        StoreGuides( target, data, GetSkyGuides( data, direction ) );
        StoreSignals( target, data, signals, 1, true );
        return;
    }

    StoreGuides( target, data, GetSurfaceGuides( data, surface, hit, direction, false, guideRandom ) );

    if ( hasSampledLamps && !isLook ) {
        StoreRestirSurface( target, surface, hit, -direction );
    }

    if ( !( hasDiffuse || hasSpecular ) ) {
        signals.AddDiffuseDistance( kLampSignalDistance );
        signals.AddSpecularDistance( kLampSignalDistance );
        StoreSignals( target, data, signals, 1, true );
        return;
    }

    float specularChance = isLook ? 0.0 : SpecularProbability( surface, -direction, ALL_LOBES );

    if ( specularChance > 0.0 && specularChance < 1.0 ) {
        specularChance = clamp( specularChance, kMinLobeChance, kMaxLobeChance );
    }

    specularChance = !hasDiffuse ? 1.0 : !hasSpecular ? 0.0 : specularChance;
    uint samples = Parameters.mFrame.y;
    SampledWavelengths lambda = RgbWavelengths();
    bool isResampled = Parameters.mRestir != 0 && specularChance < 1.0 && !isLook;
    bool hasRecorded = false;

    if ( isResampled && !hasSampledLamps ) {
        StoreRestirSurface( target, surface, hit, -direction );
    }

    for ( uint sample = 0; sample < samples; ++sample ) {
        bool isDiffuse = GetLobeSelector( pixel, sample ) >= specularChance;
        uint lobes = isDiffuse ? DIFFUSE : SPECULAR;
        gLook = look;// the last path had looks of its own
        SampledSpectrum value = SampleDirectLighting( surface, -direction, random, lambda, lobes, false );
        BSDFSample bounce = SampleBSDF( surface, -direction, random, lambda, lobes );
        float distance = 0.0;

        // ReSTIR brings all light of diffuse bounces, from one path a frame. Its density leaves out the chance of
        // a turn: pixels without one this frame take their neighbors' and the last frames' light.
        bool isLeftOut = isResampled && isDiffuse && hasRecorded;
        gFirstBouncePdf = isResampled && isDiffuse ? bounce.mPDF : 0.0;

        if ( bounce.mPDF > 0.0 && any( bounce.mValue > 0.0 ) && !isLeftOut ) {
            hasRecorded = hasRecorded || isDiffuse;
            PreviousVertex previous = ( PreviousVertex )0;
            previous.mPosition = surface.mPosition;
            previous.mNormal = GetLightContextNormal( surface );
            previous.mBSDFPDF = bounce.mIsDelta ? 0.0 : bounce.mPDF;
            previous.mIsSpread = isDiffuse || !IsSeenThrough( previous.mBSDFPDF );
            previous.mLightCount = GetLightCount( false );
            uint bounces = isDiffuse ? Parameters.mFrame.z : Parameters.mOptions.w;
            SampledSpectrum weight = bounce.mValue * GetScatteringCosine( surface, bounce.mDirection ) / bounce.mPDF;
            gDrawnReach = GetDrawnReach();
            value += TracePathWithHitDistance( GetOffsetRayOrigin( surface, bounce.mDirection ), bounce.mDirection, random, bounces, false, previous,
                         lambda, distance ) * weight;
        }

        float3 light = value.xyz / ( isDiffuse ? 1.0 - specularChance : specularChance );
        signals.mColor += light;

        if ( isDiffuse ) {
            signals.mDiffuse += light;
            signals.AddDiffuseDistance( distance );
        }
        else {
            signals.AddSpecularDistance( distance );
        }
    }

    StoreSignals( target, data, signals, samples, true );
}
#endif
