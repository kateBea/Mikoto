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

// Lights and next-event estimation ( PBRT v4 chapter 12 and 13.3 ). A light is chosen by the light
// sampler ( LightSampler.slang ): directional lights and the sky uniformly as infinite lights, point
// and spot lights and emissive triangles through the light tree. Next-event estimation weights
// the light sample against BSDF sampling with the power heuristic; a BSDF path that reaches an
// emitter asks GetEmitterSamplingPDF for the pdf light sampling would have had there.
//
//   pdf_light( x ) = P( light | p, n ) pdf( x | light )
//
// Emissive triangles are DiffuseAreaLights ( 12.5.1 ) sampled by solid angle when they cover a
// useful part of the sphere around the receiver, by area otherwise ( Shapes.slang ). Point, spot
// and directional lights keep the engine's range window, cone falloff and finite source sizes;
// they are reached by light sampling only. Emitted radiance is an illuminant spectrum at the path's
// wavelengths ( RGBIlluminantSpectrum, 4.6.3 ).

#pragma once

#include "InfiniteLights.slang"
#include "LightSampler.slang"
#include "Shapes.slang"
#include "../base/PunctualLighting_Helpers.slang"


// Veach's power heuristic (beta = 2), one sample per strategy:
//
//   w_s = p_s^2 / ( p_s^2 + p_c^2 )
//
// Both pdfs are divided by their maximum first, so a tiny emitter with a huge
// pdf cannot overflow the squares.
// ( PBRT 2.2.3, multiple importance sampling )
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

// The size of the light set next-event estimation draws from; zero means no light sampling, and
// the full count means analytical lights take part ( the hybrid modes leave them to raster ).
uint GetLightCount( bool shouldIncludeAnalyticalLights = true ) {
    SceneRecord scene = GetSceneData();
    return ( shouldIncludeAnalyticalLights ? scene.mLightCount : 0u ) + ( scene.mEmitterCount > 0 ? 1u : 0u ) + ( HasEnvironment() ? 1u : 0u );
}

bool IncludesAnalyticalLights( uint count ) {
    return count == GetLightCount( true );
}

// Kinds of SampledLight.
static const uint kSampledLightNone = 0;
static const uint kSampledLightDirectional = 1;
static const uint kSampledLightEnvironment = 2;
static const uint kSampledLightAnalytical = 3;
static const uint kSampledLightEmitter = 4;

struct SampledLight {
    uint mKind;
    uint mIndex; // LightRecord index, or EmitterRecord index for emitters
    float mPmf;
};

// Infinite lights and the tree, as BVHLightSampler counts them: the tree is one more strategy.
uint GetInfiniteLightCount( bool shouldIncludeAnalyticalLights ) {
    return ( shouldIncludeAnalyticalLights ? GetSceneData().mDirectionalLightCount : 0u ) + ( HasEnvironment() ? 1u : 0u );
}

uint GetLightStrategyCount( bool shouldIncludeAnalyticalLights ) {
    return GetInfiniteLightCount( shouldIncludeAnalyticalLights ) + ( Parameters.mLightTree != 0 ? 1u : 0u );
}

/** BVHLightSampler::Sample ( 12.6.3 ) at p with normal n ( zero in media ). Without analytical
 *  lights a tree leaf holding one yields kSampledLightAnalytical all the same; the caller counts
 *  it as no contribution, which keeps the pmf identical to GetEmitterSamplingPDF's. */
SampledLight SampleLight( float3 p, float3 n, float u, bool shouldIncludeAnalyticalLights ) {
    SampledLight light;
    light.mKind = kSampledLightNone;
    light.mIndex = 0;
    light.mPmf = 0.0;

    uint infinite = GetInfiniteLightCount( shouldIncludeAnalyticalLights );
    uint strategies = GetLightStrategyCount( shouldIncludeAnalyticalLights );

    if ( strategies == 0 ) {
        return light;
    }

    float pInfinite = float( infinite ) / float( strategies );

    if ( u < pInfinite ) {
        uint index = min( uint( u / pInfinite * float( infinite ) ), infinite - 1u );
        uint directional = shouldIncludeAnalyticalLights ? GetSceneData().mDirectionalLightCount : 0u;
        light.mKind = index < directional ? kSampledLightDirectional : kSampledLightEnvironment;
        light.mIndex = index;
        light.mPmf = 1.0 / float( strategies );
        return light;
    }

    float pmf = 1.0 - pInfinite;
    uint payload;

    if ( !SampleLightTree( Parameters.mLightTree, p, n, min( ( u - pInfinite ) / ( 1.0 - pInfinite ), kOneMinusEpsilon ), pmf, payload ) ) {
        return light;
    }

    light.mKind = ( payload & kLightTreeEmitterBit ) != 0 ? kSampledLightEmitter : kSampledLightAnalytical;
    light.mIndex = payload & kLightTreePayloadMask;
    light.mPmf = pmf;
    return light;
}

/** A lamp from the light tree alone. What isn't one ( a glowing mesh ) counts as no light, and keeps its share. */
SampledLight SampleLamp( float3 p, float3 n, float u ) {
    SampledLight light = ( SampledLight )0;
    float pmf = 1.0;
    uint payload;

    if ( SampleLightTree( Parameters.mLightTree, p, n, u, pmf, payload ) && ( payload & kLightTreeEmitterBit ) == 0 ) {
        light.mKind = kSampledLightAnalytical;
        light.mIndex = payload & kLightTreePayloadMask;
        light.mPmf = pmf;
    }

    return light;
}

// Solid-angle pdf of reaching sky direction w by light sampling: P( sky ) times the density of
// the sky's importance table ( InfiniteLights.slang ).
float GetEnvironmentSamplingPDF( uint count, float3 w ) {
    if ( count == 0 || !HasEnvironment() ) {
        return 0.0;
    }

    return GetSkyDirectionPDF( Parameters.mEnvironmentDistribution, w ) / float( GetLightStrategyCount( IncludesAnalyticalLights( count ) ) );
}

EmitterRecord LoadEmitter( uint index ) {
    return LoadBufferValue<EmitterRecord>( Parameters.mData, GetSceneData().mEmitterOffset + index * sizeof( EmitterRecord ) );
}

// The emitter's world-space corners, as EvaluateSurface reconstructs them.
void LoadEmitterTriangle( EmitterRecord emitter, out float3 p0, out float3 p1, out float3 p2 ) {
    InstanceRecord placement = LoadInstanceRecord( emitter.mInstance );
    float3x4 objectToWorld = GetObjectToWorld( placement );
    uint3 indices = LoadInstanceTriangle( placement, emitter.mTriangle );
    p0 = mul( objectToWorld, float4( LoadInstanceVertex( placement, indices.x ).mPosition.xyz, 1.0 ) );
    p1 = mul( objectToWorld, float4( LoadInstanceVertex( placement, indices.y ).mPosition.xyz, 1.0 ) );
    p2 = mul( objectToWorld, float4( LoadInstanceVertex( placement, indices.z ).mPosition.xyz, 1.0 ) );
}

/** Triangle::PDF ( 6.5.4 ) of the direction from p to x on the emitter: one over the solid angle
 *  when it is sampled spherically, otherwise the area density in solid angle, d^2 / ( A |cos theta_l| ). */
float GetEmitterDirectionPDF( EmitterRecord emitter, float3 p, float3 x, float3 lightNormal ) {
    float3 p0;
    float3 p1;
    float3 p2;
    LoadEmitterTriangle( emitter, p0, p1, p2 );
    float solidAngle = TriangleSolidAngle( p0, p1, p2, p );

    if ( UseSphericalTriangleSampling( solidAngle ) ) {
        return 1.0 / solidAngle;
    }

    float3 delta = x - p;
    float distance2 = dot( delta, delta );
    float cosine = distance2 > 0.0 ? abs( dot( lightNormal, -delta / sqrt( distance2 ) ) ) : 0.0;
    return cosine > 0.0 && emitter.mArea > 0.0 ? distance2 / ( emitter.mArea * cosine ) : 0.0;
}

// Reverse pdf for an emissive triangle hit by a BSDF path from the previous vertex ( position,
// normal ): the probability light sampling there would have produced the same point.
float GetEmitterSamplingPDF( uint triangle, Surface light, float3 previous, float3 previousNormal, uint count ) {
    SceneRecord scene = GetSceneData();

    if ( count == 0 || Parameters.mLightTree == 0 ) {
        return 0.0;
    }

    // Emitters are sorted by triangle id.
    uint low = 0;
    uint high = scene.mEmitterCount;

    while ( low < high ) {
        uint middle = low + ( high - low ) / 2;

        if ( LoadEmitter( middle ).mTriangle < triangle ) {
            low = middle + 1;
        }
        else {
            high = middle;
        }
    }

    if ( low == scene.mEmitterCount ) {
        return 0.0;
    }

    EmitterRecord emitter = LoadEmitter( low );

    if ( emitter.mTriangle != triangle ) {
        return 0.0;
    }

    bool includeAnalytical = IncludesAnalyticalLights( count );
    float pTree = 1.0 - float( GetInfiniteLightCount( includeAnalytical ) ) / float( GetLightStrategyCount( includeAnalytical ) );
    float pmf = pTree * LightTreePMF( Parameters.mLightTree, previous, previousNormal, emitter.mBitTrail );
    return pmf > 0.0 ? pmf * GetEmitterDirectionPDF( emitter, previous, light.mPosition, light.mGeometricNormal ) : 0.0;
}

/** A direction towards one sampled light, ready for ConnectLightSample: the radiance arriving
 *  along it, where its shadow ray ends, and the density it was drawn with. */
struct LightSample {
    float3 mDirection;
    SampledSpectrum mRadiance;// emitted radiance, with any attenuation and source weight
    float3 mTarget;// where the shadow ray ends, for a light at a finite distance
    float mPDF;// solid-angle density; zero marks a sample that carries no light
    bool mIsInfinite;// directional light or sky: the shadow ray has no end point
    bool mIsDelta;// reached only by light sampling, so it takes no MIS weight against the BSDF
};

// IES profile ( graphics::IesProfile, packed after the BSSRDF profiles ): intensity relative to the
// light's mean over the sphere, on a kIesHorizontalSamples × kIesVerticalSamples grid of texel centres
// ( u = φ / 2π, v = θ / π ), read bilinearly as raster's texture lookup is, wrapping in φ.
static const uint kIesHorizontalSamples = 64;
static const uint kIesVerticalSamples = 64;

float LoadLightProfile( uint offset, uint2 texel ) {
    return LoadBufferValue<float>( Parameters.mData, offset + ( texel.y * kIesHorizontalSamples + texel.x ) * sizeof( float ) );
}

float GetLightProfileFactor( LightRecord light, float3 fromLight ) {
    uint offset = asuint( light.mProfileTangent.w );
    if ( offset == 0 ) {
        return 1.0;
    }

    float3 nadir = light.mProfileNadir.xyz;
    float3 tangent = light.mProfileTangent.xyz;
    float theta = acos( clamp( dot( fromLight, nadir ), -1.0, 1.0 ) );
    float phi = atan2( dot( fromLight, cross( nadir, tangent ) ), dot( fromLight, tangent ) );
    float2 position = float2( frac( phi / kTwoPi ) * kIesHorizontalSamples, theta / PI * kIesVerticalSamples ) - 0.5;

    int2 lower = int2( floor( position ) );
    float2 t = position - float2( lower );
    uint x0 = uint( ( lower.x + int( kIesHorizontalSamples ) ) % int( kIesHorizontalSamples ) );
    uint x1 = ( x0 + 1 ) % kIesHorizontalSamples;
    uint y0 = uint( clamp( lower.y, 0, int( kIesVerticalSamples ) - 1 ) );
    uint y1 = uint( clamp( lower.y + 1, 0, int( kIesVerticalSamples ) - 1 ) );
    float top = lerp( LoadLightProfile( offset, uint2( x0, y0 ) ), LoadLightProfile( offset, uint2( x1, y0 ) ), t.x );
    float bottom = lerp( LoadLightProfile( offset, uint2( x0, y1 ) ), LoadLightProfile( offset, uint2( x1, y1 ) ), t.x );
    return lerp( top, bottom, t.y );
}

// A point, spot or directional light. `sample` places the point on a finite source ( sun disk,
// light sphere ). These are reached only by light sampling, with density one.
LightSample SampleAnalyticalLight( Surface surface, uint index, float2 sample, SampledWavelengths lambda ) {
    LightSample result = ( LightSample )0;
    SceneRecord scene = GetSceneData();
    LightRecord light = LoadBufferValue<LightRecord>( Parameters.mData, scene.mLightOffset + index * sizeof( LightRecord ) );
    float3 direction = light.mPositionType.w == 0.0 ? normalize( -light.mDirectionRadius.xyz ) : light.mPositionType.xyz - surface.mPosition;
    float distance = light.mPositionType.w == 0.0 ? RAY_MAX_DISTANCE : length( direction );
    if ( distance <= 0.0 ) {
        return result;
    }
    direction = normalize( direction );

    float3 target = light.mPositionType.xyz;
    float sourceWeight = 1.0;
    // A finite emitter must be sampled in both camera paths and hybrid shadow
    // rays. Sampling its centre repeatedly cannot form a penumbra. Keep the
    // full direct-light estimator (BSDF, cosine and source weight) together so
    // increasing light size/sample count does not brighten unoccluded lighting.
    // ( PBRT 12.5.1, area lights )
    if ( light.mSpot.z > 0.0 ) {
        if ( light.mPositionType.w == 0.0 ) {
            // Uniform solar-disk solid angle, normalized to preserve normal-incidence irradiance.
            // ( PBRT A.5, uniform cone sampling )
            float oneMinusCosMax = 2.0 * pow( sin( 0.5 * light.mSpot.z ), 2.0 );
            float oneMinusCos = sample.x * oneMinusCosMax;
            float sine = sqrt( max( 0.0, oneMinusCos * ( 2.0 - oneMinusCos ) ) );
            float phi = kTwoPi * sample.y;
            direction = ToWorld( float3( sine * cos( phi ), sine * sin( phi ), 1.0 - oneMinusCos ), direction );
            sourceWeight = 2.0 / ( 2.0 - oneMinusCosMax );
        }
        else if ( light.mPositionType.w == 1.0 ) {
            // PBRT Sphere::Sample: sample the visible spherical emitter uniformly in solid angle.
            // I/(pi*r^2) radiance and the cone PDF preserve the point source's far-field intensity.
            // ( PBRT 6.2.4 )
            float radius = light.mSpot.z;
            if ( distance <= radius ) {
                return result;// The back of a one-sided emitting sphere does not light its interior.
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
            float phi = kTwoPi * sample.y;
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
    if ( light.mPositionType.w != 0.0 ) {
        attenuation *= GetLightProfileFactor( light, -direction );
    }

    SampledSpectrum illumination = lambda.Illuminant( light.mColorIntensity.rgb * light.mColorIntensity.w );
    if ( kPathAtmosphere && light.mPositionType.w == 0 && HasAtmosphere() ) {
        AtmosphereData atmosphere = Atmosphere();
        if ( dot( normalize( -light.mDirectionRadius.xyz ), atmosphere.mSunDirection.xyz ) > 0.9999 ) {
            // The explicit sun and atmospheric sky must use the same irradiance.
            // Its air transmittance is separate from the cloud/fog shadow connection.
            // The sun's spectrum filtered by the air's transmittance ( an albedo-like spectrum ).
            illumination = lambda.Illuminant( atmosphere.mSunIlluminance.xyz ) *
                           lambda.Albedo( AtmosSunTransmittance( atmosphere, GetAtmosphereWorldOrigin( atmosphere, surface.mPosition ), direction ) );
        }
    }

    result.mDirection = direction;
    result.mRadiance = illumination * attenuation * sourceWeight;
    result.mTarget = target;
    result.mPDF = 1.0;
    result.mIsInfinite = light.mPositionType.w == 0.0;
    result.mIsDelta = true;

    return result;
}

/** The connection every light kind shares ( PBRT SampleLd, 13.3 ):
 *
 *    L_d = f( v, l ) |n . l| L_e( l ) T( x, y ) w_light / pdf_light
 *
 *  with T the transmittance along the shadow ray and w_light the power heuristic against the BSDF
 *  pdf ( one for lights only light sampling reaches ). The BSDF evaluation and the shadow ray are
 *  the two heaviest routines of next-event estimation, so every light kind goes through this one
 *  place ( see the note on shader size in PathTracing_Common.slang ). */
// The last connection's light before its shadow ray: the shadow catcher divides by it to find how much
// of that light the scene blocked. A side channel rather than an output, so next-event estimation keeps
// its one call site.
static SampledSpectrum gUnshadowedLight = SampledSpectrum( 0.0 );

#if defined( MKT_SPLIT_SIGNALS )
// How much of the last connection's light the surface scatters diffusely ( PathTracing_Signals ).
static SampledSpectrum gDirectDiffuseShare = SampledSpectrum( 0.0 );
#endif

SampledSpectrum ConnectLightSample( Surface surface, float3 view, LightSample light, uint lobes, bool areShadowsEnabled,
    MediumStack media, inout PathSampler random, SampledWavelengths lambda ) {
    gUnshadowedLight = SampledSpectrum( 0.0 );
#if defined( MKT_SPLIT_SIGNALS )
    gDirectDiffuseShare = SampledSpectrum( 0.0 );
#endif
    if ( light.mPDF <= 0.0 || !any( light.mRadiance > 0.0 ) ) {
        return SampledSpectrum( 0.0 );
    }

    // A drawn surface's look has its own answer to suns and lamps, which its own shade is part of.
    bool isDrawn = kPathDrawn && gLook.mIsActive && light.mIsDelta;
    float bsdfPDF = 0.0;
    SampledSpectrum scattered = SampledSpectrum( 1.0 );
    SampledSpectrum contribution = light.mRadiance;

    if ( !isDrawn ) {
        scattered = EvaluateBSDF( surface, view, light.mDirection, lambda, bsdfPDF, lobes );
        contribution *= scattered * GetScatteringCosine( surface, light.mDirection );
    }

    if ( !any( contribution > 0.0 ) || ( !light.mIsDelta && bsdfPDF <= 0.0 ) ) {
        return SampledSpectrum( 0.0 );
    }

    SampledSpectrum unshadowed = contribution;
#if defined( MKT_SPLIT_SIGNALS )
    gDirectDiffuseShare = isDrawn ? SampledSpectrum( 1.0 ) : GetDiffuseShare( surface, view, light.mDirection, lambda, scattered );
#endif

    if ( kPathDrawn ) {
        gDrawnReach = GetDrawnReach();
        gIsSelfShaded = false;
    }

    if ( areShadowsEnabled ) {
        float3 direction = light.mDirection;
        float maximum = RAY_MAX_DISTANCE;

        if ( !light.mIsInfinite && !GetShadowSegment( surface, light.mTarget, direction, maximum ) ) {
            return SampledSpectrum( 0.0 );
        }

        contribution *= ShadowTransmittance( surface, direction, maximum, media, random, lambda );
    }

    if ( kPathDrawn ) {
        gDrawnReach = 0.0;
        contribution *= isDrawn ? lambda.Unbounded( GetDrawnReflection( surface.mNormal, view, light.mDirection, light.mIsInfinite ) ) : SampledSpectrum( 1.0 );
    }

#if defined( MKT_PATH_GUIDING )
    // A guided vertex's bounce draws from the guide and BSDF mixture: weigh against that density.
    bsdfPDF = GetGuidedScatteringPdf( bsdfPDF, light.mDirection );
#endif

    float weight = light.mIsDelta ? 1.0 : PowerHeuristic( light.mPDF, bsdfPDF );
    gUnshadowedLight = unshadowed * weight / light.mPDF;

    return contribution * weight / light.mPDF;
}

float3 EvaluateAnalyticalDirectLighting( Surface surface, float3 view, inout PathSampler random, bool areShadowsEnabled ) {
    // The raster replacement evaluates every punctual light. Nonzero emitter
    // sizes introduce only the finite-source sampling needed for soft shadows;
    // zero-size lights keep their original deterministic directions. Raster lighting is RGB.
    SampledSpectrum result = SampledSpectrum( 0.0 );
    bool isWithoutSuns = ( Parameters.mOptions.z & kHybridWithoutSunsOption ) != 0;
    for ( uint index = 0; index < GetSceneData().mLightCount; ++index ) {
        if ( isWithoutSuns && LoadBufferValue<LightRecord>( Parameters.mData, GetSceneData().mLightOffset + index * sizeof( LightRecord ) ).mPositionType.w == 0.0 ) {
            continue;
        }

        LightSample light = SampleAnalyticalLight( surface, index, random.Get2D(), RgbWavelengths() );

        result += ConnectLightSample( surface, view, light, ALL_LOBES, areShadowsEnabled, ( MediumStack )0, random, RgbWavelengths() );
    }
    return result.xyz;
}

/** One next-event estimate ( PBRT SampleLd, 13.3 ): picks a light, draws a direction towards it
 *  and hands it to ConnectLightSample. Point, spot and directional lights are light-sampled only. */
SampledSpectrum SampleDirectLighting( Surface surface, float3 view, inout PathSampler random, SampledWavelengths lambda, uint lobes = ALL_LOBES,
    bool shouldIncludeAnalyticalLights = true, MediumStack media = ( MediumStack )0, bool areShadowsEnabled = true ) {
    float3 contextNormal = GetLightContextNormal( surface );
    // PBRT SampleLd's fixed layout: one number picks the light, the rest place the sample on it,
    // whatever kind of light is picked.
    float lightChoice = random.Get1D();
    float sampleChoice = random.Get1D();
    float2 sample = random.Get2D();
    SampledLight sampled;

    if ( kPathDrawn && gLook.mIsActive && gLook.mIsAtSun ) {
        sampled.mKind = kSampledLightDirectional;
        sampled.mIndex = gLook.mSun;
        sampled.mPmf = 1.0;
        sample = float2( 0.0 );// the middle of its disk
    }
    else {
        sampled = SampleLight( surface.mPosition, contextNormal, lightChoice, shouldIncludeAnalyticalLights );

        // The look has had the suns already.
        if ( kPathDrawn && gLook.mIsActive && sampled.mKind == kSampledLightDirectional ) {
            return SampledSpectrum( 0.0 );
        }
    }

    if ( sampled.mKind == kSampledLightNone || sampled.mPmf <= 0.0 ) {
        return SampledSpectrum( 0.0 );
    }

    LightSample light = ( LightSample )0;

    if ( sampled.mKind == kSampledLightDirectional || sampled.mKind == kSampledLightAnalytical ) {
        if ( !shouldIncludeAnalyticalLights ) {
            return SampledSpectrum( 0.0 );
        }

        light = SampleAnalyticalLight( surface, sampled.mIndex, sample, lambda );
    }
    else if ( sampled.mKind == kSampledLightEnvironment ) {
        // ImageInfiniteLight ( 12.5.3 ): directions in proportion to the sky's brightness.
        light.mDirection = SampleSkyDirection( Parameters.mEnvironmentDistribution, sampleChoice, sample, light.mPDF );
        light.mRadiance = lambda.Illuminant( EvaluateEnvironmentRadiance( light.mDirection ) );
        light.mIsInfinite = true;
    }
    else {
        EmitterRecord emitter = LoadEmitter( sampled.mIndex );
        float3 p0;
        float3 p1;
        float3 p2;
        LoadEmitterTriangle( emitter, p0, p1, p2 );

        float solidAngle = TriangleSolidAngle( p0, p1, p2, surface.mPosition );
        bool isSpherical = UseSphericalTriangleSampling( solidAngle );
        float directionPDF = 0.0;
        float3 barycentrics = isSpherical ? SampleSphericalTriangle( p0, p1, p2, surface.mPosition, sample, directionPDF ) : SampleUniformTriangle( sample );

        if ( isSpherical && directionPDF <= 0.0 ) {
            return SampledSpectrum( 0.0 );
        }

        Surface source = EvaluateSurface( emitter.mInstance, emitter.mTriangle, barycentrics.yz );
        float3 delta = source.mPosition - surface.mPosition;
        float distance2 = dot( delta, delta );

        if ( distance2 <= 0.0 ) {
            return SampledSpectrum( 0.0 );
        }

        light.mDirection = delta / sqrt( distance2 );
        float cosine = dot( source.mGeometricNormal, -light.mDirection );

        if ( ( !source.mIsEmissionTwoSided && cosine <= 0.0 ) || abs( cosine ) <= 0.0 ||
             ( source.mAlphaMode == 1 && source.mAlpha < source.mCutoff ) ) {
            return SampledSpectrum( 0.0 );
        }

        // Area sampling converts its density 1 / A to solid angle.
        if ( !isSpherical ) {
            directionPDF = emitter.mArea > 0.0 ? distance2 / ( emitter.mArea * abs( cosine ) ) : 0.0;
        }

        light.mRadiance = lambda.Illuminant( GetSurfaceEmission( source, -light.mDirection ) * ( source.mAlphaMode == 2 ? source.mAlpha : 1.0 ) );
        light.mTarget = GetOffsetRayOrigin( source, surface.mPosition - source.mPosition );
        light.mPDF = directionPDF;
    }

    // The light was itself picked with probability mPmf.
    light.mPDF *= sampled.mPmf;

    return ConnectLightSample( surface, view, light, lobes, areShadowsEnabled, media, random, lambda );
}
