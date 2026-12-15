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

// PBRT v3 homogeneous-medium code:
// Copyright (c) 1998-2016 Matt Pharr, Greg Humphreys, and Wenzel Jakob.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// - Redistributions of source code must retain the above copyright notice,
//   this list of conditions and the following disclaimer.
// - Redistributions in binary form must reproduce the above copyright notice,
//   this list of conditions and the following disclaimer in the documentation
//   and/or other materials provided with the distribution.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.

// Participating media along paths: a path-local stack of nested media updated
// at boundary crossings, homogeneous distance sampling and shadow transmittance.
//
// Distance sampling picks one wavelength lane c uniformly ( an RGB channel when rendering RGB ),
// samples t ~ sigma_t[c] e^( -sigma_t[c] t ), and divides by the lane-mixture density
//   p( t ) = 1/n sum_c sigma_t[c] e^( -sigma_t[c] t )
// which is PBRT's spectral MIS over the path's wavelengths ( 14.2.2, the one-sample balance
// heuristic ). Henyey-Greenstein follows PBRT v4's convention (both directions point away).
//
// Ref: https://pbr-book.org/3ed-2018/Volume_Scattering/Media
// https://github.com/mmp/pbrt-v3/blob/master/src/media/homogeneous.cpp
// https://pbr-book.org/4ed/Volume_Scattering/Phase_Functions
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/util/sampling.cpp

#pragma once

#include "VolumeTracking_Helpers.slang"

// Resolve the optical coefficients of the selected nested medium. An empty stack represents the
// exterior with unit refractive index.
MediumState GetMediumState( MediumStack media, uint depth ) {
    // An empty stack represents the exterior, which has an index of refraction of one.
    MediumState result = ( MediumState )0;
    result.mIOR = 1.0;
    if ( depth > 0 ) {
        MaterialRecord material = LoadMaterialRecord( media.mMaterials[depth - 1] );
        result.mAbsorption = material.mAbsorption.xyz;
        result.mScattering = material.mScattering.xyz;
        result.mAnisotropy = material.mAbsorption.w;
        result.mIOR = material.mOptical.x;
    }
    return result;
}

// Push the entered material or pop the exited medium. This stack is path-local and changes only
// when a boundary is actually crossed.
// The media around the camera, found once per frame ( PathTracing_Environment_RayGen ); paths
// from the camera or from surfaces it sees start inside them ( PBRT's camera medium ).
MediumStack LoadCameraMedia() {
    MediumStack media = ( MediumStack )0;
    uint64_t table = Parameters.mEnvironmentDistribution;

    if ( table == 0 ) {
        return media;
    }

    media.mCount = min( LoadBufferValue<uint>( table, kCameraMediaOffset * sizeof( uint ) ), kPathMediumStackCapacity );

    for ( uint i = 0; i < media.mCount; ++i ) {
        media.mMaterials[i] = LoadBufferValue<uint>( table, ( kCameraMediaOffset + 1 + i ) * sizeof( uint ) );
    }

    return media;
}

// An unbounded spectrum is at most twice its colour's largest component ( Spectrum.slang ), so
// scaling an RGB majorant by this bounds the spectral extinction.
static const float kUnboundedSpectrumMajorantScale = 2.0;

/** A medium's coefficients at the path's wavelengths. The extinction sigma_t = sigma_a + sigma_s is
 *  an unbounded spectrum; the scattering is sigma_t times the single-scattering albedo
 *  sigma_s / sigma_t as an albedo spectrum, so sigma_s <= sigma_t at every wavelength. RGB
 *  rendering keeps the channels. */
struct MediumCoefficients {
    SampledSpectrum mExtinction;
    SampledSpectrum mScattering;
};

MediumCoefficients GetMediumCoefficients( float3 absorption, float3 scattering, SampledWavelengths lambda ) {
    MediumCoefficients result;
    float3 extinction = absorption + scattering;

    if ( !lambda.IsSpectral() ) {
        result.mExtinction = RgbLanes( extinction );
        result.mScattering = RgbLanes( scattering );
        return result;
    }

    float3 albedo = select( extinction > 0.0, scattering / extinction, float3( 0.0 ) );
    result.mExtinction = lambda.Unbounded( extinction );
    result.mScattering = result.mExtinction * lambda.Albedo( albedo );
    return result;
}

// The lanes a medium samples distances from: three RGB channels or the four wavelengths.
uint GetMediumSamplingLanes( SampledWavelengths lambda ) {
    return lambda.IsSpectral() ? kSpectrumSamples : kRgbChannelCount;
}

// The majorant scale tracking needs for this mode.
float GetMediumMajorantScale( SampledWavelengths lambda ) {
    return lambda.IsSpectral() ? kUnboundedSpectrumMajorantScale : 1.0;
}

bool CrossMediumBoundary( inout MediumStack media, Surface boundary ) {
    if ( boundary.mIsFrontFace ) {
        if ( media.mCount == kPathMediumStackCapacity ) {
            return false;
        }
        media.mMaterials[media.mCount++] = boundary.mMaterial;
    }
    else if ( media.mCount > 0 ) {
        --media.mCount;
    }
    return true;
}

// Recognize an interface that changes medium bookkeeping without a refractive event. Such
// crossings do not consume the surface-scattering bounce budget.
bool IsNullMediumBoundary( Surface surface, MediumStack media ) {
    uint outside = surface.mIsFrontFace ? media.mCount : ( media.mCount > 1 ? media.mCount - 1 : 0 );
    return kPathTransmission && surface.mModel == MATERIAL_DIELECTRIC && !surface.mIsThinWalled &&
           surface.mIOR == GetMediumState( media, outside ).mIOR && surface.mTransmission == 1.0;
}

// Henyey-Greenstein p(cosTheta). Both directions point AWAY from the
// interaction, hence +2*g*cosTheta in PBRT's denominator (not the forward-ray sign).
// https://pbr-book.org/4ed/Volume_Scattering/Phase_Functions
float HenyeyGreensteinPhaseFunction( float cosTheta, float anisotropy ) {
    float denominator = 1.0 + anisotropy * anisotropy + 2.0 * anisotropy * cosTheta;
    return INV_FOUR_PI * ( 1.0 - anisotropy * anisotropy ) / ( denominator * sqrt( denominator ) );
}

float3 SampleHenyeyGreenstein( float3 view, float anisotropy, float2 sample ) {
    // Algebraic form of PBRT's inverse CDF, stable as g approaches zero.
    float k = 1.0 - 2.0 * sample.x;
    float denominator = 1.0 + anisotropy * k;
    float cosTheta = -( k + 0.5 * anisotropy * ( 3.0 + k * k ) + anisotropy * anisotropy * k +
                       0.5 * anisotropy * anisotropy * anisotropy * ( k * k - 1.0 ) ) /
                   ( denominator * denominator );
    return Hemisphere( view, clamp( cosTheta, -1.0, 1.0 ), 2.0 * PI * sample.y );
}

// Sample free flight from one lane's extinction and weight with the lane-mixture PDF.
// Both collision and no-collision outcomes retain their probability correction.
bool SampleHomogeneousMedium( MediumState medium, SampledWavelengths lambda, float maximum, float2 sample, out float distance, out SampledSpectrum weight ) {
    distance = maximum;
    MediumCoefficients coefficients = GetMediumCoefficients( medium.mAbsorption, medium.mScattering, lambda );
    if ( !any( medium.mScattering > 0.0 ) ) {
        // Pure absorption has an exact deterministic solution and needs no random walk.
        weight = exp( -coefficients.mExtinction * maximum );
        return false;
    }
    SampledSpectrum extinction = coefficients.mExtinction;
    uint lanes = GetMediumSamplingLanes( lambda );
    uint channel = min( uint( sample.x * float( lanes ) ), lanes - 1u );
    float freeFlight = extinction[channel] > 0.0 ? -log( 1.0 - sample.y ) / extinction[channel] : RAY_MAX_DISTANCE;
    bool hasScatteringEvent = freeFlight < maximum;
    distance = min( freeFlight, maximum );
    SampledSpectrum transmittance = exp( -extinction * distance );
    SampledSpectrum density = hasScatteringEvent ? extinction * transmittance : transmittance;
    float pdf = lambda.Average( density );
    weight = pdf > 0.0 ? transmittance * ( hasScatteringEvent ? coefficients.mScattering : SampledSpectrum( 1 ) ) / pdf : SampledSpectrum( 0 );
    return hasScatteringEvent;
}

// Weighted null-collision transport retains all lanes ( RGB channels or wavelengths ). Scatter,
// absorption and null events use their probabilities averaged over the lanes; the chosen
// event contributes its per-lane probability divided by that scalar probability.
// Empty density therefore has a unit weight, even inside a chromatic grid box. Spectral
// rendering doubles the RGB majorants, which then bound the unbounded spectra.
// https://jannovak.info/publications/SDTracking/index.html
// Scene fog and cloud volumes; none in the specialized shader that leaves them out ( kPathVolumes ).
uint GetSceneVolumeCount() {
    return kPathVolumes ? VolumeCount( Parameters.mVolumes ) : 0;
}

// Find the earliest candidate among overlapping scene volumes, then classify it as scattering,
// absorption or a null event. Majorants bound density while null events preserve unbiased
// continuation.
bool SampleSceneFog( float3 origin, float3 direction, float maximum, inout PcgRng random, SampledWavelengths lambda,
    out float distance, out SampledSpectrum weight, out uint mediumIndex ) {
    distance = maximum;
    weight = 1.0;
    mediumIndex = kInvalidVolumeIndex;
    uint count = GetSceneVolumeCount();
    float cursor = 0;
    float majorantScale = GetMediumMajorantScale( lambda );

    while ( cursor < maximum ) {
        float nearest = maximum;
        float majorant = 0;
        uint candidateIndex = kInvalidVolumeIndex;
        for ( uint index = 0; index < count; ++index ) {
            VolumeRecord medium = LoadVolume( Parameters.mVolumes, index );
            float entry;
            float exit;
            if ( !any( medium.mExtinctionMajorant.xyz > 0 ) ||
                 !VolumeRayInterval( medium, origin, direction, entry, exit ) ) {
                continue;
            }
            entry = max( entry, cursor );
            exit = min( exit, nearest );
            if ( exit <= entry ) {
                continue;
            }

            float candidate;
            float bound;
            if ( SampleVolumeCandidate( Parameters.mVolumes, medium, origin, direction, entry, exit,
                     random, candidate, bound, majorantScale ) ) {
                nearest = candidate;
                majorant = bound;
                candidateIndex = index;
            }
        }
        if ( candidateIndex == kInvalidVolumeIndex ) {
            return false;
        }

        VolumeRecord medium = LoadVolume( Parameters.mVolumes, candidateIndex );
        float3 position = origin + direction * nearest;
        float density = VolumeDensity( Parameters.mVolumes, medium, position, false );
        if ( IsAnalyticVolume( medium ) ) {
            // Analytic height sampling/transmittance use the same unclipped
            // exponential profile; its local majorant already includes density.
            float3 coefficient = medium.mAbsorptionDensity.xyz + medium.mScatteringPhase.xyz;
            density = majorant / ( majorantScale * max( coefficient.x, max( coefficient.y, coefficient.z ) ) );
        }
        float3 scatteringCoefficient = GetVolumeScattering( medium, position, density );
        MediumCoefficients coefficients = GetMediumCoefficients( medium.mAbsorptionDensity.xyz + medium.mScatteringPhase.xyz - scatteringCoefficient,
                                                                 scatteringCoefficient, lambda );
        SampledSpectrum scattering = coefficients.mScattering * density / majorant;
        SampledSpectrum absorption = ( coefficients.mExtinction - coefficients.mScattering ) * density / majorant;
        float scatterProbability = lambda.Average( scattering );
        float absorbProbability = lambda.Average( absorption );
        float choice = random.Get1D();
        if ( choice < scatterProbability ) {
            weight *= scattering / scatterProbability;
            distance = nearest;
            mediumIndex = candidateIndex;
            return true;
        }
        if ( choice < scatterProbability + absorbProbability ) {
            weight = 0;
            distance = nearest;
            return false;
        }
        float nullProbability = 1.0 - scatterProbability - absorbProbability;
        weight *= max( 0.0, 1.0 - scattering - absorption ) / nullProbability;
        if ( !any( weight > 0 ) ) {
            return false;
        }
        // Only the globally nearest candidate may change the weight. Advancing
        // all constituents together avoids weighting beyond another's event.
        cursor = asfloat( asuint( nearest ) + 1u );
    }
    return false;
}

// Beer transmittance is exact for analytic fog; ratio tracking is only necessary
// for procedural/grid density. Independent media multiply their transmittances.
// https://pbr-book.org/4ed/Volume_Scattering/Transmittance
// https://pbr-book.org/4ed/Light_Transport_II_Volume_Rendering/Volume_Scattering_Integrators#VolPathIntegrator::SampleLd
// Multiply each intersected volume transmittance estimate along the finite segment. Volumes
// disabled for shadow transport are skipped.
SampledSpectrum SceneFogTransmittance( float3 origin, float3 direction, float maximum, inout PcgRng random, SampledWavelengths lambda ) {
    SampledSpectrum transmittance = 1.0;
    uint count = GetSceneVolumeCount();
    for ( uint index = 0; index < count; ++index ) {
        VolumeRecord medium = LoadVolume( Parameters.mVolumes, index );
        float entry;
        float exit;
        if ( medium.mFlags.z == 0 || !any( medium.mExtinctionMajorant.xyz > 0 ) ||
             !VolumeRayInterval( medium, origin, direction, entry, exit ) ) {
            continue;
        }
        entry = max( entry, 0.0 );
        exit = min( exit, maximum );
        if ( exit <= entry ) {
            continue;
        }
        SampledSpectrum extinction = GetMediumCoefficients( medium.mAbsorptionDensity.xyz, medium.mScatteringPhase.xyz, lambda ).mExtinction;
        SampledSpectrum analyticExtinction = lambda.IsSpectral() ? lambda.Unbounded( medium.mExtinctionMajorant.xyz ) : RgbLanes( medium.mExtinctionMajorant.xyz );
        transmittance *= TrackVolumeTransmittance( Parameters.mVolumes, medium, origin, direction, entry, exit, random,
                                                   extinction, analyticExtinction, GetMediumMajorantScale( lambda ) );
        if ( !any( transmittance > 0 ) ) {
            return 0;
        }
    }

    return transmittance;
}

float GetScatteringCosine( Surface surface, float3 direction ) {
    return surface.mModel == MATERIAL_MEDIUM ? 1.0 : abs( dot( surface.mNormal, direction ) );
}

// The normal light sampling and MIS weigh lights by: none where light arrives from every side
// ( media, and hair, which scatters through its fibres ).
float3 GetLightContextNormal( Surface surface ) {
    return surface.mModel == MATERIAL_MEDIUM || surface.mModel == MATERIAL_HAIR ? float3( 0.0 ) : surface.mNormal;
}

// Connection rays cross only null interfaces. Refractive glass is a true specular
// boundary and blocks this straight connection, just as in a unidirectional path tracer.
// Follow a shadow segment through transparent null boundaries and active media. Opaque/non-null
// boundaries block the connection; medium extinction attenuates each traversed interval.
SampledSpectrum ShadowTransmittance( Surface surface, float3 direction, float maximum, MediumStack media, inout PathSampler random, SampledWavelengths lambda ) {
    if ( kPathTransmission && surface.mModel == MATERIAL_DIELECTRIC && !surface.mIsThinWalled && dot( surface.mGeometricNormal, direction ) < 0.0 ) {
        if ( !CrossMediumBoundary( media, surface ) ) {
            return SampledSpectrum( 0 );
        }
    }
    float3 origin = GetOffsetRayOrigin( surface, direction );
    SampledSpectrum transmittance = SampledSpectrum( 1 );

    // Ratio tracking draws a varying count of numbers from a generator hashed from the shadow ray,
    // as PBRT's VolPathIntegrator::SampleLd does, so it takes no sampler dimensions.
    PcgRng tracking = MakePcgRng( HashDirection( origin ), HashDirection( direction ) );

    for ( uint crossing = 0; crossing < kPathBoundaryCrossingLimit; ++crossing ) {
        Surface boundary;
        Hit hit;
        bool hasBoundaryIntersection = IntersectSurface( origin, direction, maximum, random, boundary, hit, false, true );

        // A real occluder makes the connection zero regardless of its fog transmittance.
        if ( hasBoundaryIntersection && !IsNullMediumBoundary( boundary, media ) ) {
            return SampledSpectrum( 0 );
        }

        float distance = hasBoundaryIntersection ? hit.mDistance : maximum;
        MediumState medium = GetMediumState( media, media.mCount );
        transmittance *= exp( -GetMediumCoefficients( medium.mAbsorption, medium.mScattering, lambda ).mExtinction * distance );
        if ( media.mCount == 0 && GetSceneVolumeCount() != 0 ) {
            transmittance *= SceneFogTransmittance( origin, direction, distance, tracking, lambda );
        }
        if ( !hasBoundaryIntersection ) {
            return transmittance;
        }
        if ( !CrossMediumBoundary( media, boundary ) ) {
            return SampledSpectrum( 0 );
        }
        float3 next = GetOffsetRayOrigin( boundary, direction );
        maximum = max( 0.0, maximum - dot( next - origin, direction ) );
        origin = next;
    }
    return SampledSpectrum( 0 );
}

// The shadow segment from a surface to a point, for ShadowTransmittance: its direction and its
// length, which stops just short of the target. False when the two coincide.
bool GetShadowSegment( Surface surface, float3 target, out float3 direction, out float maximum ) {
    float3 origin = GetOffsetRayOrigin( surface, target - surface.mPosition );
    float3 delta = target - origin;
    float distance = length( delta );

    direction = distance > 0.0 ? delta / distance : float3( 0.0 );
    maximum = NextFloat( distance, false );

    return distance > 0.0;
}
