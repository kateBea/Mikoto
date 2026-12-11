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

// Next-event estimation: sample analytic lights, emissive triangles and the
// environment, and weight them against BSDF-sampled paths that hit the same
// emitters with multiple importance sampling.
//
// Light selection is one discrete distribution over
//   [ analytic lights..., emissive group, environment ]
// whose probabilities enter both the light-sampling estimate and the reverse
// pdf used when a BSDF path hits an emitter.
//
// Ref: https://pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/A_Better_Path_Tracer

#pragma once

#include "PunctualLighting_Helpers.slang"

// Veach's power heuristic (beta = 2), one sample per strategy:
//
//   w_s = p_s^2 / ( p_s^2 + p_c^2 )
//
// Both pdfs are divided by their maximum first, so a tiny emitter with a huge
// pdf cannot overflow the squares.
// Ref: https://pbr-book.org/4ed/Monte_Carlo_Integration/Improving_Efficiency#MultipleImportanceSampling
float PowerHeuristic( float sampledPDF, float competingPDF ) {
    float scale = max( sampledPDF, competingPDF );
    if ( scale <= 0.0 ) {
        return 0.0;
    }

    sampledPDF /= scale;
    competingPDF /= scale;
    return sampledPDF * sampledPDF / ( sampledPDF * sampledPDF + competingPDF * competingPDF );
}

bool HasEnvironment() {
    SceneRecord scene = GetSceneData();
    return HasAtmosphere() || ( GetViewEffects().mBackground.w > 0.0 &&
                                  ( scene.mHasFaces != 0 || scene.mEnvironment >= 0 || Parameters.mFrame.w != 0 ) );
}

uint GetLightCount( bool shouldIncludeAnalyticalLights = true ) {
    SceneRecord scene = GetSceneData();
    return ( shouldIncludeAnalyticalLights ? scene.mLightCount : 0u ) + ( scene.mEmitterCount > 0 ? 1u : 0u ) + ( HasEnvironment() ? 1u : 0u );
}

// Power-proportional light selection (PBRT PowerLightSampler) stored as a CDF
// (binary search) mixed with a small uniform term instead of an alias table.
// Each entry is ( pmf, cdf ).
// Ref: https://pbr-book.org/4ed/Light_Sources/Light_Sampling#PowerLightSampler
float2 GetLightDistributionEntry( uint index ) {
    return LoadBufferValue<float2>( Parameters.mData, Parameters.mLightDistribution + index * sizeof( float2 ) );
}

float GetLightSelectionProbability( uint index, uint count ) {
    if ( count == 0 ) {
        return 0.0;
    }
    if ( Parameters.mLightDistribution == 0 ) {
        return 1.0 / float( count );
    }
    // Renormalize the CDF over the chosen interval. Hybrid indirect omits analytical lights.
    uint first = count == GetLightCount() ? 0u : GetSceneData().mLightCount;
    if ( index < first || index >= first + count ) {
        return 0.0;
    }
    float lower = first > 0 ? GetLightDistributionEntry( first - 1 ).x : 0.0;
    float upper = GetLightDistributionEntry( first + count - 1 ).x;
    return GetLightDistributionEntry( index ).y / ( upper - lower );
}

// Picks a light index from the selection distribution; probability receives its pmf.
uint SampleLight( float sample, bool shouldIncludeAnalyticalLights, out float probability ) {
    uint count = GetLightCount( shouldIncludeAnalyticalLights );
    uint first = shouldIncludeAnalyticalLights ? 0u : GetSceneData().mLightCount;
    if ( Parameters.mLightDistribution == 0 ) {
        probability = 1.0 / float( count );
        return first + min( uint( sample * count ), count - 1 );
    }
    float lower = first > 0 ? GetLightDistributionEntry( first - 1 ).x : 0.0;
    float upper = GetLightDistributionEntry( first + count - 1 ).x;
    float target = min( lerp( lower, upper, sample ), NextFloat( upper, false ) );
    uint low = first;
    uint high = first + count - 1;
    while ( low < high ) {
        uint middle = low + ( high - low ) / 2;
        if ( target >= GetLightDistributionEntry( middle ).x ) {
            low = middle + 1;
        }
        else {
            high = middle;
        }
    }
    probability = GetLightSelectionProbability( low, count );
    return low;
}

// Solid-angle pdf of reaching a sky direction by light sampling: the environment
// is sampled uniformly over the sphere, so pdf = P( environment ) / ( 4 pi ).
float GetEnvironmentSamplingPDF( uint count ) {
    return count > 0 && HasEnvironment() ? INV_FOUR_PI * GetLightSelectionProbability(
                                                             GetSceneData().mLightCount + ( GetSceneData().mEmitterCount > 0 ? 1u : 0u ), count )
                                         : 0.0;
}

// Reverse pdf for an emissive triangle hit by a BSDF path: the probability light
// sampling would have produced the same point, in solid angle from `previous`:
//
//   pdf_w = P( group ) P( triangle | group ) / area * d^2 / |cos theta_light|
float GetEmitterSamplingPDF( uint triangle, Surface light, float3 previous, uint count ) {
    SceneRecord scene = GetSceneData();
    if ( count == 0 ) {
        return 0.0;
    }

    // Triangle order allows logarithmic lookup when a BSDF ray reaches an emitter.
    uint low = 0;
    uint high = scene.mEmitterCount;
    while ( low < high ) {
        uint middle = low + ( high - low ) / 2;
        EmitterRecord candidate = LoadBufferValue<EmitterRecord>( Parameters.mData, scene.mEmitterOffset + middle * sizeof( EmitterRecord ) );
        if ( candidate.mTriangle < triangle ) {
            low = middle + 1;
        }
        else {
            high = middle;
        }
    }
    if ( low == scene.mEmitterCount ) {
        return 0.0;
    }

    EmitterRecord emitter = LoadBufferValue<EmitterRecord>( Parameters.mData, scene.mEmitterOffset + low * sizeof( EmitterRecord ) );
    float3 delta = light.mPosition - previous;
    float distance2 = dot( delta, delta );
    float cosine = distance2 > 0.0 ? abs( dot( light.mGeometricNormal, -delta / sqrt( distance2 ) ) ) : 0.0;
    if ( emitter.mTriangle != triangle || cosine <= 0.0 || emitter.mArea <= 0.0 ) {
        return 0.0;
    }
    return GetLightSelectionProbability( scene.mLightCount, count ) * emitter.mProbability * distance2 / ( emitter.mArea * cosine );
}

float3 EvaluateAnalyticalLight( Surface surface, float3 view, uint index, uint lobes, inout uint random, bool areShadowsEnabled,
    MediumStack media = ( MediumStack )0 ) {
    SceneRecord scene = GetSceneData();
    LightRecord light = LoadBufferValue<LightRecord>( Parameters.mData, scene.mLightOffset + index * sizeof( LightRecord ) );
    float3 direction = light.mPositionType.w == 0.0 ? normalize( -light.mDirectionRadius.xyz ) : light.mPositionType.xyz - surface.mPosition;
    float distance = light.mPositionType.w == 0.0 ? RAY_MAX_DISTANCE : length( direction );
    if ( distance <= 0.0 ) {
        return float3( 0.0 );
    }
    direction = normalize( direction );

    float3 target = light.mPositionType.xyz;
    float sourceWeight = 1.0;
    // A finite emitter must be sampled in both camera paths and hybrid shadow
    // rays. Sampling its centre repeatedly cannot form a penumbra. Keep the
    // full direct-light estimator (BSDF, cosine and source weight) together so
    // increasing light size/sample count does not brighten unoccluded lighting.
    // https://pbr-book.org/4ed/Light_Sources/Area_Lights
    if ( light.mSpot.z > 0.0 ) {
        float2 sample = SamplePCG2D( random );
        if ( light.mPositionType.w == 0.0 ) {
            // Uniform solar-disk solid angle, normalized to preserve normal-incidence irradiance.
            // https://pbr-book.org/4ed/Sampling_Algorithms/Sampling_Multidimensional_Functions
            float oneMinusCosMax = 2.0 * pow( sin( 0.5 * light.mSpot.z ), 2.0 );
            float oneMinusCos = sample.x * oneMinusCosMax;
            float sine = sqrt( max( 0.0, oneMinusCos * ( 2.0 - oneMinusCos ) ) );
            float phi = 2.0 * PI * sample.y;
            direction = ToWorld( float3( sine * cos( phi ), sine * sin( phi ), 1.0 - oneMinusCos ), direction );
            sourceWeight = 2.0 / ( 2.0 - oneMinusCosMax );
        }
        else if ( light.mPositionType.w == 1.0 ) {
            // PBRT Sphere::Sample: sample the visible spherical emitter uniformly in solid angle.
            // I/(pi*r^2) radiance and the cone PDF preserve the point source's far-field intensity.
            // https://pbr-book.org/4ed/Shapes/Spheres
            float radius = light.mSpot.z;
            if ( distance <= radius ) {
                return float3( 0.0 );// The back of a one-sided emitting sphere does not light its interior.
            }
            float sinMax = radius / distance;
            float sin2Max = sinMax * sinMax;
            float cosMax = sqrt( max( 0.0, 1.0 - sin2Max ) );
            float oneMinusCosMax = sin2Max / ( 1.0 + cosMax );
            float cosTheta = 1.0 - sample.x * oneMinusCosMax;
            // Cancel sin^2(thetaMax) algebraically to keep the point-source limit finite.
            float sin2ThetaRatio = sample.x * ( 2.0 - sample.x * oneMinusCosMax ) / ( 1.0 + cosMax );
            float cosAlpha = sinMax * sin2ThetaRatio + cosTheta * sqrt( max( 0.0, 1.0 - sin2ThetaRatio ) );
            float sinAlpha = sqrt( max( 0.0, 1.0 - cosAlpha * cosAlpha ) );
            float phi = 2.0 * PI * sample.y;
            float3 normal = ToWorld( -float3( sinAlpha * cos( phi ), sinAlpha * sin( phi ), cosAlpha ), direction );
            target += radius * normal;
            direction = normalize( target - surface.mPosition );
            sourceWeight = 2.0 / ( 1.0 + cosMax );
        }
    }

    // Range and cone attenuation preserve the engine's punctual-light convention.
    float attenuation = 1.0;
    if ( light.mPositionType.w != 0.0 ) {
        float falloff = saturate( 1.0 - pow( distance / max( light.mDirectionRadius.w, 0.0001 ), 4.0 ) );
        attenuation = falloff * falloff / max( distance * distance, 0.0001 );
    }
    if ( light.mPositionType.w == 2.0 ) {
        attenuation *= GetSpotConeAttenuation( dot( -direction, normalize( light.mDirectionRadius.xyz ) ), light.mSpot.x, light.mSpot.y );
    }

    float3 illumination = light.mColorIntensity.rgb * light.mColorIntensity.w;
    if ( light.mPositionType.w == 0 && HasAtmosphere() ) {
        AtmosphereData atmosphere = Atmosphere();
        if ( dot( normalize( -light.mDirectionRadius.xyz ), atmosphere.mSunDirection.xyz ) > 0.9999 ) {
            // The explicit sun and atmospheric sky must use the same irradiance.
            // Its air transmittance is separate from the cloud/fog shadow connection.
            illumination = atmosphere.mSunIlluminance.xyz * AtmosSunTransmittance( atmosphere,
                                                                GetAtmosphereWorldOrigin( atmosphere, surface.mPosition ), direction );
        }
    }
    float pdf;
    float3 contribution = EvaluateBSDF( surface, view, direction, pdf, lobes ) * GetScatteringCosine( surface, direction ) *
                          illumination * attenuation * sourceWeight;
    if ( !any( contribution > 0.0 ) ) {
        return float3( 0.0 );
    }
    float3 transmittance = !areShadowsEnabled ? float3( 1 ) : light.mPositionType.w == 0.0 ? ShadowTransmittance( surface, direction, RAY_MAX_DISTANCE, media, random )
                                                                                : ShadowTransmittanceTo( surface, target, media, random );
    return contribution * transmittance;
}

float3 EvaluateAnalyticalDirectLighting( Surface surface, float3 view, inout uint random, bool areShadowsEnabled ) {
    // The raster replacement evaluates every punctual light. Nonzero emitter
    // sizes introduce only the finite-source sampling needed for soft shadows;
    // zero-size lights keep their original deterministic directions.
    float3 result = float3( 0.0 );
    for ( uint index = 0; index < GetSceneData().mLightCount; ++index ) {
        result += EvaluateAnalyticalLight( surface, view, index, ALL_LOBES, random, areShadowsEnabled );
    }
    return result;
}

// One next-event estimate (PBRT SampleLd):
//
//   L_d = f( v, l ) |n.l| L_e( l ) T( x, y ) / pdf_light * w_light
//
// with T the transmittance along the shadow ray and w_light the power heuristic
// against the BSDF pdf. Delta lights take w = 1. Within the emissive group the
// triangle is chosen by its power/area CDF.
float3 SampleDirectLighting( Surface surface, float3 view, inout uint random, uint lobes = ALL_LOBES, bool shouldIncludeAnalyticalLights = true,
    MediumStack media = ( MediumStack )0, bool areShadowsEnabled = true ) {
    SceneRecord scene = GetSceneData();
    uint count = GetLightCount( shouldIncludeAnalyticalLights );
    if ( count == 0 ) {
        return float3( 0.0 );
    }

    float probability;
    uint selected = SampleLight( SamplePCG1D( random ), shouldIncludeAnalyticalLights, probability );
    if ( selected < scene.mLightCount ) {
        // Analytical sources use light sampling only. Secondary misses exclude their sun disk,
        // and point-source spheres are not scene geometry, so this proposal has MIS weight one.
        return EvaluateAnalyticalLight( surface, view, selected, lobes, random, areShadowsEnabled, media ) / probability;
    }

    float3 direction;
    float3 emission;
    float lightPDF;
    Surface light = ( Surface )0;
    bool isEnvironmentSample = selected >= scene.mLightCount + ( scene.mEmitterCount > 0 ? 1u : 0u );
    if ( isEnvironmentSample ) {
        // PBRT UniformInfiniteLight proposal, evaluated against our HDR sky/map.
        // Uniform sphere sampling stays unbiased for cubemaps, panoramas and LUTs.
        // https://pbr-book.org/4ed/Light_Sources/Infinite_Area_Lights
        float2 sample = SamplePCG2D( random );
        float cosine = 1.0 - 2.0 * sample.x;
        direction = Hemisphere( float3( 0, 1, 0 ), cosine, 2.0 * PI * sample.y );
        emission = EvaluateEnvironmentRadiance( direction );
        lightPDF = GetEnvironmentSamplingPDF( count );
    }
    else {
        float choose = SamplePCG1D( random );
        uint low = 0;
        uint high = scene.mEmitterCount - 1;
        while ( low < high ) {
            uint middle = low + ( high - low ) / 2;
            EmitterRecord candidate = LoadBufferValue<EmitterRecord>( Parameters.mData, scene.mEmitterOffset + middle * sizeof( EmitterRecord ) );
            if ( choose >= candidate.mCDF ) {
                low = middle + 1;
            }
            else {
                high = middle;
            }
        }

        EmitterRecord emitter = LoadBufferValue<EmitterRecord>( Parameters.mData, scene.mEmitterOffset + low * sizeof( EmitterRecord ) );
        float2 sample = SamplePCG2D( random );
        float u = sqrt( sample.x );
        light = EvaluateSurface( emitter.mInstance, emitter.mTriangle, float2( u * ( 1.0 - sample.y ), u * sample.y ) );
        float3 delta = light.mPosition - surface.mPosition;
        float distance2 = dot( delta, delta );
        if ( distance2 <= 0.0 ) {
            return float3( 0.0 );
        }
        direction = delta / sqrt( distance2 );
        float cosine = dot( light.mGeometricNormal, -direction );
        if ( ( !light.mIsEmissionTwoSided && cosine <= 0.0 ) || abs( cosine ) <= 0.0 ||
             ( light.mAlphaMode == 1 && light.mAlpha < light.mCutoff ) ) {
            return float3( 0.0 );
        }
        emission = light.mEmission * ( light.mAlphaMode == 2 ? light.mAlpha : 1.0 );
        lightPDF = probability * emitter.mProbability * distance2 / ( emitter.mArea * abs( cosine ) );
    }

    float bsdfPDF;
    float3 value = EvaluateBSDF( surface, view, direction, bsdfPDF, lobes );
    if ( lightPDF <= 0.0 || bsdfPDF <= 0.0 || !any( emission > 0.0 ) ) {
        return float3( 0.0 );
    }
    float3 transmittance = !areShadowsEnabled ? float3( 1 ) : isEnvironmentSample ? ShadowTransmittance( surface, direction, RAY_MAX_DISTANCE, media, random )
                                                                : ShadowTransmittanceTo( surface, GetOffsetRayOrigin( light, surface.mPosition - light.mPosition ), media, random );
    return value * emission * transmittance * GetScatteringCosine( surface, direction ) * PowerHeuristic( lightPDF, bsdfPDF ) / lightPDF;
}
