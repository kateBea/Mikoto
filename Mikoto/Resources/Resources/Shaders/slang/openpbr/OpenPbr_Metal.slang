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

// OpenPBR's metal ( the base's metalness part ): a GGX conductor with the F82-tint Fresnel, and a
// second lobe that gives back the energy single-scattering GGX loses. Directions are in the local
// shading frame ( z along the normal ) and f excludes the cosine, as pbrt's BxDFs ( BxDFs.slang ).
// https://academysoftwarefoundation.github.io/OpenPBR/#model/basesubstrate/metal

#include "../pbrt/BxDFs.slang"
#include "OpenPbr_Tables.slang"

// F82-tint ( Hoffman 2023, "Generalization of Adobe's Fresnel Model", as OpenPBR adopts it ):
// Schlick's curve from the base colour r, pulled down near grazing by an edge tint t so that at
// mu_max = cos 82° = 1/7 it reaches t times Schlick's value:
//
//   F( mu ) = r + ( 1 - r ) ( 1 - mu )^5 - b mu ( 1 - mu )^6
//   b      = ( r + ( 1 - r ) ( 1 - mu_max )^5 ) ( 1 - t ) / ( mu_max ( 1 - mu_max )^6 )
//
// A white tint gives b = 0: plain Schlick, glTF's metal.
static const float OpenPbrF82CosineMax = 1.0 / 7.0;

SampledSpectrum OpenPbrF82B( SampledSpectrum r, SampledSpectrum t ) {
    const float complement = 1.0 - OpenPbrF82CosineMax;
    const float complement5 = complement * complement * complement * complement * complement;
    return ( r + ( 1.0 - r ) * complement5 ) * ( 1.0 - t ) / ( OpenPbrF82CosineMax * complement5 * complement );
}

SampledSpectrum OpenPbrF82Tint( SampledSpectrum r, SampledSpectrum t, float cosTheta ) {
    float complement = 1.0 - saturate( cosTheta );
    float complement5 = complement * complement * complement * complement * complement;
    return saturate( r + ( ( 1.0 - r ) - OpenPbrF82B( r, t ) * cosTheta * complement ) * complement5 );
}

// Its cosine-weighted hemispherical average, 2 * integral of F( mu ) mu over [0, 1]:
// 2 ∫ ( 1 - mu )^5 mu = 1/21 and 2 ∫ mu^2 ( 1 - mu )^6 = 1/126.
SampledSpectrum OpenPbrF82TintAverage( SampledSpectrum r, SampledSpectrum t ) {
    return saturate( r + ( 1.0 - r ) / 21.0 - OpenPbrF82B( r, t ) / 126.0 );
}

// OpenPBR's anisotropic roughness: alpha = roughness² stretched along the tangent and squeezed
// along the bitangent, keeping their geometric mean at alpha only for anisotropy zero:
//
//   alpha_t = alpha sqrt( 2 / ( 1 + ( 1 - a )^2 ) ),   alpha_b = ( 1 - a ) alpha_t
static const float OpenPbrMinimumAlpha = 1e-6;// roughness 0.001: microfacet lobes stay finite

float2 OpenPbrAnisotropicAlpha( float roughness, float anisotropy ) {
    float alpha = roughness * roughness;
    float2 result = float2( alpha );
    if ( anisotropy > 0.0 ) {
        float squeeze = 1.0 - anisotropy;
        result.x = alpha * sqrt( 2.0 / ( 1.0 + squeeze * squeeze ) );
        result.y = squeeze * result.x;
    }
    return max( result, float2( OpenPbrMinimumAlpha ) );
}

// OpenPBR's microfacet lobes take masking and shadowing as independent, G2 = G1( wo ) G1( wi ), as
// Adobe's library does and as its energy tables were integrated with. pbrt's height-correlated
// 1 / ( 1 + Lambda( wo ) + Lambda( wi ) ) is slightly brighter at grazing angles, so mixing the two
// would leave the compensated metal above one.
float OpenPbrSmithG2( TrowbridgeReitzDistribution distribution, float3 wo, float3 wi ) {
    return distribution.G1( wo ) * distribution.G1( wi );
}

// Thin-film interference ( OpenPBR's thin_film layer ) blends the interface's Fresnel toward the
// film's Airy reflectance over the substrate, at each wavelength of the path ( pbrt's
// EvaluateThinFilm, Belcour and Barla 2017 ): film is ( weight, film IOR, thickness in nm ), lambda
// the path's wavelengths or zero for RGB.
SampledSpectrum OpenPbrApplyThinFilm( SampledSpectrum fresnel, float3 film, float cosTheta, SampledSpectrum substrateF0, float4 lambda ) {
    return film.x > 0.0 ? lerp( fresnel, EvaluateThinFilm( film, cosTheta, substrateF0, lambda ), film.x ) : fresnel;
}

// Below this alpha single-scattering GGX loses too little energy to matter ( Adobe's
// OpenPBR_MinAlphaWithVisibleEnergyLoss ): the compensation lobe is skipped.
static const float OpenPbrMinimumCompensatedAlpha = 1e-4;

/** The metal lobe pair. f = f_single + f_multiple:
 *
 *    f_single   = D( wm ) G1( wo ) G1( wi ) F82( wo . wm ) / ( 4 mu_o mu_i )
 *    f_multiple = F_avg^2 ( 1 - E( mu_o ) ) ( 1 - E( mu_i ) ) / ( pi ( 1 - E_avg ) )
 *
 *  E( mu ) is a white GGX conductor's directional albedo and E_avg its cosine-weighted average
 *  ( OpenPbr_Tables ). For a white metal the pair reflects everything: integrating f_multiple
 *  mu_i over the hemisphere gives exactly 1 - E( mu_o ), what f_single loses ( Kulla and Conty
 *  2017 ). The colour enters squared: light bouncing between facets meets the metal at least
 *  twice. Adobe's library uses the same scale. Sampling picks the single-scattering VNDF or the
 *  compensation's uniform hemisphere by each lobe's estimated albedo; the pdf is their mix. */
struct OpenPbrMetalBxDF {
    TrowbridgeReitzDistribution mDistribution;
    SampledSpectrum mF0;              // base colour
    SampledSpectrum mTint;            // specular colour, the edge tint
    SampledSpectrum mMultipleScale;   // F_avg^2
    float mEnergyComplementOut;       // 1 - E( mu_o )
    float mAverageEnergyComplement;   // 1 - E_avg
    float mTableAlpha;                // the isotropic alpha the tables are read at
    float mSingleProbability;         // chance of sampling the single-scattering lobe
    float3 mFilm;                     // thin film ( weight, IOR, nm ); weight zero without one
    float4 mLambda;

    SampledSpectrum SingleScattering( float3 wo, float3 wi ) {
        if ( !SameHemisphere( wo, wi ) || wo.z <= 0.0 ) {
            return SampledSpectrum( 0.0 );
        }
        float3 wm = wi + wo;
        if ( dot( wm, wm ) == 0.0 ) {
            return SampledSpectrum( 0.0 );
        }
        wm = normalize( wm );
        float cosTheta = abs( dot( wo, wm ) );
        SampledSpectrum F = OpenPbrApplyThinFilm( OpenPbrF82Tint( mF0, mTint, cosTheta ), mFilm, cosTheta, mF0, mLambda );
        return mDistribution.D( wm ) * F * OpenPbrSmithG2( mDistribution, wo, wi ) / ( 4.0 * wi.z * wo.z );
    }

    float SinglePdf( float3 wo, float3 wi ) {
        if ( !SameHemisphere( wo, wi ) || wo.z <= 0.0 ) {
            return 0.0;
        }
        float3 wm = wo + wi;
        if ( dot( wm, wm ) == 0.0 ) {
            return 0.0;
        }
        wm = normalize( wm );
        return mDistribution.PDF( wo, wm ) / ( 4.0 * abs( dot( wo, wm ) ) );
    }

    // ( 1 - E( mu_i ) ) / ( 1 - E_avg ), capped at 1 / mu_i as Adobe's does: near grazing at low
    // roughness the ratio would otherwise give a few directions huge weights.
    float CompensationFactor( OpenPbrTableBindings tables, float cosTheta ) {
        float ratio = OpenPbrIdealMetalEnergyComplement( tables, mTableAlpha, cosTheta ) / max( mAverageEnergyComplement, 1e-6 );
        return min( ratio, 1.0 / max( cosTheta, 1e-6 ) );
    }

    SampledSpectrum MultipleScattering( OpenPbrTableBindings tables, float3 wo, float3 wi ) {
        if ( mTableAlpha < OpenPbrMinimumCompensatedAlpha || !SameHemisphere( wo, wi ) || wi.z <= 0.0 ) {
            return SampledSpectrum( 0.0 );
        }
        return mMultipleScale * ( mEnergyComplementOut * CompensationFactor( tables, wi.z ) * kInvPi );
    }

    SampledSpectrum f( OpenPbrTableBindings tables, float3 wo, float3 wi ) {
        return SingleScattering( wo, wi ) + MultipleScattering( tables, wo, wi );
    }

    float PDF( float3 wo, float3 wi ) {
        float multiplePdf = SameHemisphere( wo, wi ) && wi.z > 0.0 ? 1.0 / kTwoPi : 0.0;
        return mSingleProbability * SinglePdf( wo, wi ) + ( 1.0 - mSingleProbability ) * multiplePdf;
    }

    BxDFSample Sample_f( OpenPbrTableBindings tables, float3 wo, float uc, float2 u ) {
        if ( wo.z <= 0.0 ) {
            return InvalidBxDFSample();
        }

        float3 wi;
        if ( uc < mSingleProbability ) {
            wi = Reflect( wo, mDistribution.Sample_wm( wo, u ) );
        }
        else {
            // Uniform over the hemisphere: z = u.x is uniform in cos theta, which is uniform in
            // solid angle ( Archimedes ), pdf 1 / 2 pi.
            float z = u.x;
            float radius = sqrt( max( 0.0, 1.0 - z * z ) );
            float phi = kTwoPi * u.y;
            wi = float3( radius * cos( phi ), radius * sin( phi ), z );
        }

        float pdf = PDF( wo, wi );
        if ( pdf <= 0.0 ) {
            return InvalidBxDFSample();
        }
        return MakeBxDFSample( f( tables, wo, wi ), wi, pdf, kBxDFReflection | kBxDFGlossy );
    }
};

/** Builds the metal for a view direction: roughness and anisotropy as OpenPBR's specular_roughness
 *  and specular_roughness_anisotropy, colours as base_color and specular_color. */
OpenPbrMetalBxDF MakeOpenPbrMetal( OpenPbrTableBindings tables, float3 wo, float roughness, float anisotropy, SampledSpectrum baseColor, SampledSpectrum edgeTint ) {
    OpenPbrMetalBxDF metal;
    float2 alpha = OpenPbrAnisotropicAlpha( roughness, anisotropy );
    metal.mDistribution.mAlphaX = alpha.x;
    metal.mDistribution.mAlphaY = alpha.y;
    metal.mF0 = baseColor;
    metal.mTint = edgeTint;
    metal.mFilm = float3( 0.0 );
    metal.mLambda = float4( 0.0 );

    SampledSpectrum average = OpenPbrF82TintAverage( baseColor, edgeTint );
    metal.mMultipleScale = average * average;

    // The tables are isotropic, so an anisotropic lobe reads them at the isotropic alpha, as Adobe's
    // does: a rough, strongly anisotropic white metal then returns up to about 5% too much.
    metal.mTableAlpha = roughness * roughness;
    bool compensated = metal.mTableAlpha >= OpenPbrMinimumCompensatedAlpha;
    metal.mEnergyComplementOut = compensated ? OpenPbrIdealMetalEnergyComplement( tables, metal.mTableAlpha, saturate( wo.z ) ) : 0.0;
    metal.mAverageEnergyComplement = compensated ? OpenPbrIdealMetalAverageEnergyComplement( tables, metal.mTableAlpha ) : 1.0;

    // Each lobe's albedo, by its brightest lane: the single lobe returns about F_avg E( mu_o ),
    // the compensation F_avg^2 ( 1 - E( mu_o ) ).
    float single = MaxComponent( average ) * ( 1.0 - metal.mEnergyComplementOut );
    float multiple = MaxComponent( metal.mMultipleScale ) * metal.mEnergyComplementOut;
    metal.mSingleProbability = single + multiple > 0.0 ? single / ( single + multiple ) : 1.0;
    return metal;
}
