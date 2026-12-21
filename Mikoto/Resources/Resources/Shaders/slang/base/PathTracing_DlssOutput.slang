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

#pragma once

// The DLSS Ray Reconstruction output module of the path tracer's ray generation ( MKT_PATH_OUTPUT ):
// current-frame HDR radiance, and the material, depth and motion guides RR reads.

#include "PathTracing_RayGeneration.slang"

// Copyright (c) 2023-2026 NVIDIA CORPORATION. All rights reserved.
// Copyright 2026 ケイト
// SPDX-License-Identifier: Apache-2.0
// Specular albedo and homogeneous reprojection adapted from:
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/8c0ef8357b19acd05f5ae988a6c9cb912f39909b/shaders/dlss_util.h


struct DlssRayData {
    float4x4 mViewProjection;
    float4x4 mPreviousViewProjection;
    uint4 mImages0;
    uint4 mImages1;
    uint64_t mPreviousPositions;
    uint mWidth;
    uint mHeight;
    float4 mJitter;
    uint4 mGuideOptions;
};

float2 GetDlssMotion( DlssRayData data, float4 currentWorld, float4 previousWorld ) {
    float4 current = mul( data.mViewProjection, currentWorld );
    float4 previous = mul( data.mPreviousViewProjection, previousWorld );
    if ( data.mJitter.z == 0 || current.w <= 0 || previous.w <= 0 ) {
        return 0;
    }
    // GenerateCameraRay uses a top-left pixel origin and flips NDC Y.
    const float2 ndcToPixel = float2( .5, -.5 );
    return ( previous.xy / previous.w - current.xy / current.w ) * ndcToPixel * float2( data.mWidth, data.mHeight );
}

// Primary-surface replacement follows the clear specular transmission chain.
// The noisy transport stays unchanged; these virtual positions are only RR guides.
// Adapted from NVIDIA's Apache-2.0 clear-glass implementation:
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/8c0ef8357b19acd05f5ae988a6c9cb912f39909b/shaders/pathtrace_functions.h.slang
static const uint kDlssMaxGlassLayers = 8;
static const float kDlssClearTransmission = .9;
static const float kDlssClearRoughness = .05;
static const float kDlssClearOpacity = .99;
static const float kDlssClearTransmittance = .9;

struct DlssGlassGuide {
    Surface mSurface;
    float3 mPosition;
    float3 mPreviousPosition;
};

float3 GetDlssPreviousPosition( DlssRayData data, Hit hit ) {
    return GetPreviousHitPosition( data.mPreviousPositions, hit.mInstance, hit.mTriangle, hit.mBarycentrics );
}

bool IsDlssClearGlass( Surface surface ) {
    return kPathTransmission &&
           surface.mOpenPbr.mTransmissionWeight > kDlssClearTransmission &&
           surface.mOpenPbr.mSpecularRoughness < kDlssClearRoughness &&
           surface.mAlpha >= kDlssClearOpacity &&
           !any( surface.mScattering > 0 );
}

bool GetDlssGlassGuide( DlssRayData data, Surface primary, float3 cameraDirection,
    inout PathSampler random, out DlssGlassGuide guide ) {
    guide = ( DlssGlassGuide )0;
    if ( data.mGuideOptions.x == 0 || !IsDlssClearGlass( primary ) ) {
        return false;
    }

    Surface surface = primary;
    float3 direction = cameraDirection;
    float pathLength = 0;
    float3 transmittance = 1;
    MediumStack media = LoadCameraMedia();
    uint scatteringDepth = 0;

    for ( uint layer = 0; layer < kDlssMaxGlassLayers; ++layer ) {
        // Match transport's boundary bookkeeping and bounce budget. Otherwise a
        // dark, bounce-limited path would receive a bright albedo from behind it.
        bool isNullBoundary = IsNullMediumBoundary( surface, media );
        if ( !isNullBoundary && ++scatteringDepth >= Parameters.mFrame.z ) {
            return false;
        }

        if ( surface.mOpenPbr.mThinWalled ) {
            // A thin pane has no interior segment and leaves direction unchanged; its colour tints.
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
                // Total internal reflection stays inside the current medium.
                direction = reflect( direction, surface.mNormal );
            }
        }

        Surface next;
        Hit hit;
        // Fixed alpha coverage keeps guide edges stable across stochastic frames.
        if ( !IntersectSurface( GetOffsetRayOrigin( surface, direction ), direction, RAY_MAX_DISTANCE,
                 random, next, hit, false, false, true ) ) {
            return false;
        }
        float segmentLength = length( next.mPosition - surface.mPosition );
        pathLength += segmentLength;
        transmittance *= exp( -GetMediumState( media, media.mCount ).mAbsorption * segmentLength );
        if ( min( transmittance.x, min( transmittance.y, transmittance.z ) ) < kDlssClearTransmittance ) {
            // Strong absorption/tint no longer describes a clear view of the rear surface.
            return false;
        }
        if ( IsDlssClearGlass( next ) ) {
            surface = next;
            continue;
        }
        if ( next.mModel == MATERIAL_MEDIUM || any( next.mScattering > 0 ) ) {
            return false;
        }

        guide.mSurface = next;
        guide.mPosition = primary.mPosition + cameraDirection * pathLength;
        // Previous vertices include rigid motion, skinning, cloth and foliage.
        // Move the virtual point by the rear surface's actual deformation delta.
        guide.mPreviousPosition = guide.mPosition + GetDlssPreviousPosition( data, hit ) - next.mPosition;
        return true;
    }
    return false;
}

void RenderDlssInputs( uint2 pixel ) {
    DlssRayData data = LoadBufferValue<DlssRayData>( Parameters.mReconstruction, 0 );
    float3 origin;
    float3 direction;
    GenerateCameraRay( pixel, kPixelCenter + data.mJitter.xy, origin, direction );

    // A stable primary ray supplies the geometric guides. Alpha coverage uses
    // a fixed threshold, avoiding stochastic guide changes from frame to frame.
    // Guides must not flicker: each pixel draws them from the first sample of its own stream.
    PathSampler guideSeed = StartPathSampler( pixel, 0, kDlssGuideSeedSalt );
    Surface surface;
    Hit hit;
    bool hasPrimarySurface = IntersectSurface( origin, direction, RAY_MAX_DISTANCE, guideSeed, surface, hit, false, false, true );
    float3 diffuse = 0;
    float3 specular = 0;
    float4 normalRoughness = float4( 0, 0, 1, 1 );
    float depth = 1.0;
    float2 motion = 0;
    if ( hasPrimarySurface ) {
        GetSurfaceGuideAlbedos( surface, dot( surface.mNormal, -direction ), diffuse, specular );
        normalRoughness = float4( surface.mNormal, surface.mOpenPbr.mSpecularRoughness );
        float3 position = surface.mPosition;
        float3 previous = GetDlssPreviousPosition( data, hit );
        DlssGlassGuide glass;
        if ( GetDlssGlassGuide( data, surface, direction, guideSeed, glass ) ) {
            float fresnel = FrDielectric( saturate( dot( surface.mNormal, -direction ) ), surface.mIsFrontFace ? surface.mIOR : 1.0 / surface.mIOR );
            diffuse = lerp( glass.mSurface.mOpenPbr.mBaseColor, surface.mOpenPbr.mBaseColor, fresnel );
            normalRoughness = float4( glass.mSurface.mNormal, glass.mSurface.mOpenPbr.mSpecularRoughness );
            position = glass.mPosition;
            previous = glass.mPreviousPosition;
        }
        float4 clip = mul( data.mViewProjection, float4( position, 1 ) );
        depth = saturate( clip.z / clip.w );
        motion = GetDlssMotion( data, float4( position, 1 ), float4( previous, 1 ) );
    }
    else if ( Parameters.mCamera.w == 0 ) {
        // A perspective sky is at infinity: w=0 cancels camera translation.
        // Parallel orthographic sky rays have no finite projected point.
        motion = GetDlssMotion( data, float4( direction, 0 ), float4( direction, 0 ) );
    }

    // RR consumes fresh radiance, including glass/media, rather than the running
    // beauty average or NRD's demodulated lobes. It owns its temporal history.
    uint samples = max( Parameters.mFrame.y, 1u );
    float3 color = 0;

    // With ReSTIR the first camera sample's first surface is recorded for it, and the light ReSTIR
    // resamples there is added by Restir_Comp; a pixel left without one stays invalid.
    if ( Parameters.mRestir != 0 ) {
        ClearRestirSurface( pixel );
    }

    // Paths end in the radiance cache where their bounces spread wide enough ( RadianceCache.slang ),
    // unless this frame resets it: its slots hold nothing yet.
    bool hasRadianceCache = Parameters.mRadianceCache != 0 && LoadRadianceCacheFrame( Parameters.mRadianceCache ).mReset == 0;
    gRadianceCacheMode = hasRadianceCache ? kRadianceCacheQuery : kRadianceCacheOff;

    for ( uint sample = 0; sample < samples; ++sample ) {
        gWritesRestirSurface = Parameters.mRestir != 0 && sample == 0;
        PathSampler random = StartPathSampler( pixel, GetFrameSampleBase() + sample );
        SampledWavelengths lambda = StartWavelengths( random );
        float2 offset = kPixelCenter + data.mJitter.xy;
        if ( samples > 1 ) {
            offset += random.Get2D() - .5;
        }
        float3 cameraOrigin;
        float3 cameraDirection;
        GenerateCameraRay( pixel, offset, cameraOrigin, cameraDirection );
        float4 lensRight = GetViewEffects().mLensRight;
        if ( lensRight.w > 0 ) {
            ApplyDepthOfField( lensRight, GetViewEffects().mLensUp, GetViewEffects().mLensForward.xyz,
                random.Get2D(), cameraOrigin, cameraDirection );
        }
        // RR receives RGB radiance: the film converts each sample's spectrum.
        color += lambda.ToRgb( TracePath( cameraOrigin, cameraDirection, random, Parameters.mFrame.z, true, ( PreviousVertex )0, lambda ) );
    }
    RayImages[data.mImages0.x][pixel] = float4( color / float( samples ), 1 );
    RayImages[data.mImages0.y][pixel] = float4( diffuse, 1 );
    RayImages[data.mImages0.z][pixel] = float4( specular, 1 );
    RayImages[data.mImages0.w][pixel] = normalRoughness;
    RayImages[data.mImages1.x][pixel] = float4( depth, 0, 0, 0 );
    RayImages[data.mImages1.y][pixel] = float4( motion, 0, 0 );
}

// Salt of the fixed per-pixel stream the reconstruction guides are traced with.
static const uint kDlssGuideSeedSalt = 0x27d4eb2fu;
