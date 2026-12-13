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

// Generate NRD surface guides and separated diffuse/specular radiance signals. Unsupported
// media/transmission paths keep their base radiance instead of inventing opaque-surface guides.

#pragma once

#if MKT_NRD_AVAILABLE
#include "NRD.hlsli"

// Exact front-end encodings from the pinned NRD SDK; embedded shaders use the same
// oct-normal/linear-roughness configuration. Guides use FP16 storage; lights are scene-linear.
// NRD's finite out-of-range depth rejects pixels without a single-surface guide.
static const float kNrdUnsupportedViewDepth = 1000000.0;
static const uint kNrdLobeSelectionSeedSalt = 0x68bc21ebu;
static const float kNrdMinLobeProbability = 0.25;
static const float kNrdMaxLobeProbability = 0.75;
static const uint kNrdBayerPeriod = 2u;
static const uint kNrdBayerSampleCount = kNrdBayerPeriod * kNrdBayerPeriod;
// REBLUR hit-distance normalization: same A/B/C values as DenoiserModule.
static const float3 kNrdHitDistanceParameters = float3( 3, .1, 20 );
static const uint kNrdReblurMethod = 0u;

struct DenoiserRayData {
    float4x4 mWorldToView;
    uint4 mImages0;
    uint4 mImages1;
    uint64_t mPreviousPositions;
    uint mEnabled;
    uint mMethod;
    float4 mJitter;
};

DenoiserRayData GetDenoiserRayData() {
    return LoadBufferValue<DenoiserRayData>( Parameters.mDenoiser, 0 );
}

// True when a nonempty volume overlaps the camera-to-surface segment, where opaque NRD
// surface guides cannot describe the result. Only that segment counts: an unrelated
// sky cloud does not invalidate the guide of a nearby solid.
bool DoesPrimaryRayIntersectMedium( float3 origin, float3 direction, float maximum ) {
    uint count = VolumeCount( Parameters.mVolumes );
    for ( uint index = 0; index < count; ++index ) {
        VolumeRecord medium = LoadVolume( Parameters.mVolumes, index );
        float entry;
        float exit;
        if ( any( medium.mExtinctionMajorant.xyz > 0 ) &&
            VolumeRayInterval( medium, origin, direction, entry, exit ) &&
            min( exit, maximum ) > max( entry, 0.0 ) ) {
            return true;
        }
    }
    return false;
}

// Produce surface guides, motion and separated radiance for NRD, or retain a progressive
// camera-path estimate for unsupported transport. The base-image validity flag selects the
// later reconstruction path.
void RenderDenoiserInputs( uint2 pixel ) {
    DenoiserRayData nrd = GetDenoiserRayData();
    // Finite out-of-range depth excludes unsupported pixels from surface denoising.
    RayImages[nrd.mImages0.x][pixel] = 0;
    RayImages[nrd.mImages0.y][pixel] = 0;
    RayImages[nrd.mImages0.z][pixel] = float4( 0, 0, 1, 1 );
    RayImages[nrd.mImages0.w][pixel] = float4( kNrdUnsupportedViewDepth, 0, 0, 0 );
    RayImages[nrd.mImages1.x][pixel] = 0;
    RayImages[nrd.mImages1.y][pixel] = 1;
    RayImages[nrd.mImages1.z][pixel] = 1;
    RayImages[nrd.mImages1.w][pixel] = 0;
    bool isFullPathTracingEnabled = Parameters.mFrame.w != 0;
    PathSampler random = StartPathSampler( pixel, GetFrameSampleBase() );
    float3 origin;
    float3 direction;
    GenerateCameraRay( pixel, kPixelCenter + ( isFullPathTracingEnabled ? nrd.mJitter.xy : float2( 0 ) ), origin, direction );
    Surface s;
    Hit hit;
    bool hasPrimarySurface = IntersectSurface( origin, direction, RAY_MAX_DISTANCE, random, s, hit, !isFullPathTracingEnabled );
    bool doesPrimaryRayCrossMedium = isFullPathTracingEnabled && DoesPrimaryRayIntersectMedium( origin, direction, hasPrimarySurface ? hit.mDistance : RAY_MAX_DISTANCE );

    // A single opaque guide cannot describe stochastic medium, refraction or thin-lens
    // paths. Keep the existing transport for these pixels, without smearing their silhouettes.
    // Classify whether this pixel has a valid single-surface denoising contract. Refraction,
    // subsurface paths, lens blur and primary media require different guide information.
    bool areSurfaceGuidesSupported = nrd.mEnabled != 0 && hasPrimarySurface && s.mModel != MATERIAL_DIELECTRIC && s.mModel != MATERIAL_SUBSURFACE &&
                     s.mModel != MATERIAL_UNLIT && s.mModel != MATERIAL_HAIR && !s.mIsEmissionOnly && s.mTransmission == 0 &&
                     ( !isFullPathTracingEnabled || ( !doesPrimaryRayCrossMedium && GetViewEffects().mLensRight.w == 0 ) );
    // Unsupported pixels keep their depth out of NRD's denoising range.
    if ( hasPrimarySurface ) {
        RayImages[nrd.mImages0.z][pixel] = NRD_FrontEnd_PackNormalAndRoughness( s.mNormal, s.mRoughness, 0 );
        float3 previousPosition = GetPreviousHitPosition( nrd.mPreviousPositions, hit.mInstance, hit.mTriangle, hit.mBarycentrics );
        RayImages[nrd.mImages1.x][pixel] = float4( previousPosition - s.mPosition, 0 );
    }

    // Camera fallbacks and both filtered lobes share one transport call site.
    // Keeping independent RenderPathTracing/RenderHybridLighting calls here
    // cloned the entire integrator and stalled Vulkan pipeline creation.
    bool isCameraPathFallbackRequired = isFullPathTracingEnabled && !areSurfaceGuidesSupported;
    uint previousSamples = uint( nrd.mJitter.z );
    uint samples = Parameters.mFrame.y;
    if ( isCameraPathFallbackRequired ) {
        uint cap = Parameters.mOptions.w;
        samples = min( samples, cap - min( previousSamples, cap ) );
    }

    // Accumulate diffuse and specular signals separately with their hit-distance statistics.
    // Unsupported camera paths accumulate the full-radiance fallback instead.
    float3 diffuse = 0;
    float3 specular = 0;
    float3 fallback = 0;
    float diffuseHit = 0;
    uint diffuseHitSamples = 0;
    float specularHit = NRD_FrontEnd_SpecHitDistAveraging_Begin();
    uint selectionSeed = Parameters.mFrame.x ^ kNrdLobeSelectionSeedSalt;
    float selectionJitter = HashToUnitFloat( selectionSeed );
    uint bayerIndex = ( pixel.x & ( kNrdBayerPeriod - 1u ) ) * kNrdBayerPeriod +
        ( ( pixel.y & ( kNrdBayerPeriod - 1u ) ) ^ ( pixel.x & ( kNrdBayerPeriod - 1u ) ) );
    float specularProbability = hasPrimarySurface ? SpecularProbability( s, -direction, ALL_LOBES ) : 1.0;
    if ( specularProbability > 0 && specularProbability < 1 ) {
        specularProbability = clamp( specularProbability, kNrdMinLobeProbability, kNrdMaxLobeProbability );
    }
    if ( !isFullPathTracingEnabled ) {
        specularProbability = ( Parameters.mOptions.z & kHybridGiOption ) == 0 ? 1.0 :
            ( Parameters.mOptions.z & kHybridReflectionsOption ) == 0 ? 0.0 : specularProbability;
    }
    for ( uint sample = 0; sample < samples; ++sample ) {
        float3 cameraOrigin = origin;
        float3 cameraDirection = direction;
        if ( isCameraPathFallbackRequired ) {
            random = StartPathSampler( pixel, GetFrameSampleBase() + sample );
        }

        // Each sample's wavelengths ( RGB unless spectral path tracing is on ).
        SampledWavelengths lambda = StartWavelengths( random );

        if ( isCameraPathFallbackRequired ) {
            GenerateCameraRay( pixel, random.Get2D(), cameraOrigin, cameraDirection );
            float4 lensRight = GetViewEffects().mLensRight;
            if ( lensRight.w > 0 ) {
                ApplyDepthOfField( lensRight, GetViewEffects().mLensUp, GetViewEffects().mLensForward.xyz,
                    random.Get2D(), cameraOrigin, cameraDirection );
            }
        }

        // One probability-compensated path per sample, rather than two full
        // transport paths. Bayer + shared temporal rotation supplies both lobes
        // in a 3x3 neighborhood for NRD hit-distance reconstruction.
        float selector = frac( ( float( bayerIndex ) + 0.5 ) / float( kNrdBayerSampleCount ) + selectionJitter + float( sample ) * 0.5 );
        bool isDiffuseLobe = selector >= specularProbability;
        float selectionWeight = isCameraPathFallbackRequired ? 1.0 : rcp( isDiffuseLobe ? 1.0 - specularProbability : specularProbability );
        if ( !isCameraPathFallbackRequired && ( !hasPrimarySurface || ( !isFullPathTracingEnabled && ( Parameters.mOptions.z & ( isDiffuseLobe ? kHybridGiOption : kHybridReflectionsOption ) ) == 0 ) ) ) {
            continue;
        }

        float3 rayOrigin = cameraOrigin;
        float3 rayDirection = cameraDirection;
        SampledSpectrum value = 0;
        SampledSpectrum weight = 1;
        float distance = 0;
        uint depth = isFullPathTracingEnabled ? Parameters.mFrame.z : ( isDiffuseLobe ? Parameters.mFrame.z : Parameters.mOptions.w ) + 1u;
        PreviousVertex previous = ( PreviousVertex )0;
        bool shouldTraceContinuation = true;

        if ( !isCameraPathFallbackRequired ) {
            uint lobes = isDiffuseLobe ? DIFFUSE : SPECULAR;
            value = SampleDirectLighting( s, -direction, random, lambda, lobes, isFullPathTracingEnabled );
            shouldTraceContinuation = depth > 0;
            if ( shouldTraceContinuation ) {
                BSDFSample bounce = SampleBSDF( s, -direction, random, lambda, lobes );
                shouldTraceContinuation = bounce.mPDF > 0 && any( bounce.mValue > 0 );
                if ( shouldTraceContinuation ) {
                    previous.mPosition = s.mPosition;
                    previous.mNormal = s.mNormal;
                    previous.mBSDFPDF = bounce.mIsDelta ? 0 : bounce.mPDF;
                    previous.mLightCount = GetLightCount( isFullPathTracingEnabled );
                    rayOrigin = GetOffsetRayOrigin( s, bounce.mDirection );
                    rayDirection = bounce.mDirection;
                    weight = bounce.mValue * abs( dot( s.mNormal, bounce.mDirection ) ) / bounce.mPDF;
                    --depth;
                }
            }
        }

        if ( shouldTraceContinuation ) {
            value += TracePathWithHitDistance( rayOrigin, rayDirection, random, depth,
                         isCameraPathFallbackRequired, previous, lambda, distance ) *
                     weight;
        }

        // The film: NRD's signals stay RGB.
        float3 radiance = lambda.ToRgb( value );

        if ( isCameraPathFallbackRequired ) {
            fallback += radiance;
        }
        else if ( isDiffuseLobe ) {
            diffuse += radiance * selectionWeight;
            if ( distance > 0 ) {
                diffuseHit += distance;
                ++diffuseHitSamples;
            }
        }
        else {
            specular += radiance * selectionWeight;
            if ( distance > 0 ) {
                NRD_FrontEnd_SpecHitDistAveraging_Add( specularHit, distance );
            }
        }
    }

    if ( !areSurfaceGuidesSupported ) {
        float3 sum = isCameraPathFallbackRequired ? fallback : diffuse + specular;
        float3 history = previousSamples > 0 ? RayTextures[Parameters.mHistory].Load( int3( pixel, 0 ) ).rgb : float3( 0 );
        float3 average = ( history * float( previousSamples ) + sum ) / float( max( previousSamples + samples, 1u ) );
        RayImages[Parameters.mAuxiliary][pixel] = float4( average, 1 );
        if ( isFullPathTracingEnabled ) {
            RayImages[Parameters.mOutput][pixel] = float4( average, 1 );
        }
        else {
            float3 direct = hasPrimarySurface && Parameters.mOptions.y != 0 ? SampleHybridDirectLighting( s, -direction, random ) : float3( 0 );
            RayImages[Parameters.mOutput][pixel] = ResolveHybridDirectHistory( pixel, direct, hasPrimarySurface );
        }
        // Glass and media retain the unfiltered progressive reference.
        RayImages[nrd.mImages1.w][pixel] = float4( average, 0 );
        return;
    }

    diffuseHit /= max( diffuseHitSamples, 1u );
    NRD_FrontEnd_SpecHitDistAveraging_End( specularHit );
    diffuse /= max( samples, 1u );
    specular /= max( samples, 1u );
    float3 diffuseFactor;
    float3 specularFactor;
    // Remove the material factors expected by NRD before packing its signals. The same factors
    // are stored for reconstruction after denoising.
    float3 guideF0 = s.mF90 > 0.0 ? s.mF0 / s.mF90 : float3( 0 );
    NRD_MaterialFactors( s.mNormal, -direction, s.mBase * ( 1 - s.mMetallic ), guideF0, s.mRoughness, diffuseFactor, specularFactor );
    if ( s.mHasCustomSpecular ) {
        // NRD has no F90 input. Reweight its unit-F90 approximation as a whole
        // and retain epsilon only for safe demodulation, not reconstruction.
        diffuseFactor = max( s.mBase * ( 1 - s.mMetallic ) * GetSpecularDiffuseScale(
            s.mDielectricF0, s.mSpecularStrength, dot( s.mNormal, -direction ) ), float3( NRD_MATERIAL_FACTOR_MIN_SCALE ) );
        specularFactor = max( specularFactor * s.mF90, float3( NRD_MATERIAL_FACTOR_MIN_SCALE ) );
    }
    if ( s.mIridescence.x > 0.0 ) {
        // Use the same directional film factors for demodulation and subsequent
        // reconstruction; otherwise NRD would wash away the interference colour.
        float cosine = saturate( dot( s.mNormal, -direction ) );
        specularFactor = max( lerp( specularFactor, saturate( GetIridescenceLayerFresnel(
            s.mDielectricF0 * s.mSpecularStrength, s.mBase, s.mMetallic, cosine, s.mIridescence ) ), s.mIridescence.x ), float3( NRD_MATERIAL_FACTOR_MIN_SCALE ) );
        diffuseFactor = max( lerp( diffuseFactor, s.mBase * ( 1.0 - s.mMetallic ) *
            GetIridescenceDiffuseTransmission( s.mDielectricF0 * s.mSpecularStrength, cosine, s.mIridescence ), s.mIridescence.x ), float3( NRD_MATERIAL_FACTOR_MIN_SCALE ) );
    }
    if ( any( s.mSheenColor > 0.0 ) ) {
        // A coloured fibre layer is not represented by the base GGX F0. Keep
        // demodulation and reconstruction on the same layered reflectance so
        // bright sheen is not amplified through a tiny base-specular factor.
        float scale = GetSheenBaseScale( s.mSheenColor, s.mSheenAlbedo, s.mUseSimplerVisibilityTerm );
        float energy = s.mSheenAlbedo * GetSheenLobeScale( s.mSheenAlbedo, s.mUseSimplerVisibilityTerm );
        diffuseFactor = max( diffuseFactor * scale, float3( NRD_MATERIAL_FACTOR_MIN_SCALE ) );
        specularFactor = clamp( specularFactor * scale + s.mSheenColor * energy, float3( NRD_MATERIAL_FACTOR_MIN_SCALE ), float3( 1 ) );
    }
    // The clear coat over the base ( MaterialBSDF ), and glass, whose whole signal is specular:
    // demodulating refraction by a 4% F0 would amplify it 25 times before filtering.
    ApplyCoatToGuides( s, dot( s.mNormal, -direction ), diffuseFactor, specularFactor );
    if ( IsTransmissiveGuide( s ) ) {
        specularFactor = float3( 1 );
    }
    diffuseFactor = max( diffuseFactor, float3( NRD_MATERIAL_FACTOR_MIN_SCALE ) );
    specularFactor = max( specularFactor, float3( NRD_MATERIAL_FACTOR_MIN_SCALE ) );
    float viewZ = mul( nrd.mWorldToView, float4( s.mPosition, 1 ) ).z;
    float4 packedDiffuse;
    float4 packedSpecular;
    // Use the packing required by the selected NRD method. REBLUR and RELAX differ in their
    // hit-distance/radiance signal encoding.
    if ( nrd.mMethod == kNrdReblurMethod ) {
        packedDiffuse = REBLUR_FrontEnd_PackRadianceAndNormHitDist( diffuse / diffuseFactor,
            REBLUR_FrontEnd_GetNormHitDist( diffuseHit, viewZ, kNrdHitDistanceParameters, 1 ), true );
        packedSpecular = REBLUR_FrontEnd_PackRadianceAndNormHitDist( specular / specularFactor,
            REBLUR_FrontEnd_GetNormHitDist( specularHit, viewZ, kNrdHitDistanceParameters, s.mRoughness ), true );
    }
    else {
        packedDiffuse = RELAX_FrontEnd_PackRadianceAndHitDist( diffuse / diffuseFactor, diffuseHit, true );
        packedSpecular = RELAX_FrontEnd_PackRadianceAndHitDist( specular / specularFactor, specularHit, true );
    }
    RayImages[nrd.mImages0.x][pixel] = packedDiffuse;
    RayImages[nrd.mImages0.y][pixel] = packedSpecular;
    RayImages[nrd.mImages0.z][pixel] = NRD_FrontEnd_PackNormalAndRoughness( s.mNormal, s.mRoughness, 0 );
    RayImages[nrd.mImages0.w][pixel] = float4( viewZ, 0, 0, 0 );
    // A skipped diffuse lobe on a pure metal/black base must not receive a
    // neighboring dielectric's diffuse reconstruction through the epsilon factor.
    float3 diffuseResolveFactor = s.mMetallic >= 0.999 || !any( s.mBase > 0 ) ||
        GetSheenBaseScale( s.mSheenColor, s.mSheenAlbedo, s.mUseSimplerVisibilityTerm ) <= 0.0 ? float3( 0 ) : diffuseFactor;
    RayImages[nrd.mImages1.y][pixel] = float4( diffuseResolveFactor, 1 );
    RayImages[nrd.mImages1.z][pixel] = float4( s.mF90 == 0.0 && !any( s.mSheenColor > 0.0 ) ? float3( 0 ) : specularFactor, 1 );
    float3 base = isFullPathTracingEnabled ? s.mEmission : float3( 0 );
    RayImages[nrd.mImages1.w][pixel] = float4( base, 1 );
    // Keep a raw image for disabled/split comparisons; NRD never feeds its output
    // back into the tracer's progressive reference history.
    RayImages[Parameters.mAuxiliary][pixel] = float4( diffuse + specular + base, 1 );
    if ( isFullPathTracingEnabled ) {
        RayImages[Parameters.mOutput][pixel] = float4( diffuse + specular + base, 1 );
    }
    else {
        // NRD filters indirect lobes. The direct-light shadow average has its
        // own sample count/reset flag and must work with either NRD backend.
        float3 direct = Parameters.mOptions.y != 0 ? SampleHybridDirectLighting( s, -direction, random ) : float3( 0 );
        RayImages[Parameters.mOutput][pixel] = ResolveHybridDirectHistory( pixel, direct, hasPrimarySurface );
    }
}

#endif
