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

// OpenPBR's opaque dielectric base ( the glossy-diffuse substrate ): a GGX dielectric interface over
// an EON diffuse body, layered by albedo scaling. Directions are in the local shading frame
// ( z along the normal ) and f excludes the cosine, as pbrt's BxDFs.
// https://academysoftwarefoundation.github.io/OpenPBR/#model/basesubstrate/glossy-diffuse

#include "OpenPbr_Metal.slang"
#include "../base/EonDiffuse_Helpers.slang"

// Keeps the scaled F0 below a mirror: specular_weight may push it past one.
static const float OpenPbrMaximumF0 = 0.9999;

float OpenPbrIorFromF0( float f0 ) {
    float root = sqrt( saturate( f0 ) );
    return ( 1.0 + root ) / ( 1.0 - root );
}

// specular_weight scales the interface's F0 and turns it back into an index ( the specification's
// "modulated IOR" ): weight 0 index-matches the base to its surroundings, so its reflection
// vanishes. A relative index below one ( leaving a denser medium ) keeps its side.
float OpenPbrApplySpecularWeightToIor( float eta, float weight ) {
    float scaled = min( OpenPbrF0FromIor( eta ) * weight, OpenPbrMaximumF0 );
    float modulated = OpenPbrIorFromF0( scaled );
    return eta < 1.0 ? 1.0 / modulated : modulated;
}

/** The glossy-diffuse base. With the interface's directional reflectance E_s( mu ):
 *
 *    f          = f_specular + f_diffuse
 *    f_specular = specular_color D( wm ) G1( wo ) G1( wi ) F( wo . wm, eta ) / ( 4 mu_o mu_i )
 *    f_diffuse  = EON( rho, r )( wo, wi ) ( 1 - E_s( mu_o ) ) ( 1 - E_s( mu_i ) ) / ( 1 - <E_s> )
 *
 *  The diffuse body only sees light the interface didn't reflect, on the way in and on the way out;
 *  dividing by 1 - <E_s> makes the scaling reciprocal and gives back exactly what the specular lobe
 *  doesn't reflect ( OpenPBR's albedo-scaling layering, Kulla and Conty 2017 ). The opaque-dielectric
 *  table holds 1 - E_s for each IOR, alpha and mu, the interface's multiple scattering included in
 *  what passes to the body. A white base with a white specular colour therefore reflects everything.
 *  Sampling picks the VNDF or a cosine-weighted direction by each lobe's estimated albedo. */
struct OpenPbrOpaqueDielectricBxDF {
    TrowbridgeReitzDistribution mDistribution;
    float mEta;                          // relative index, specular_weight applied
    SampledSpectrum mSpecularColor;
    SampledSpectrum mAlbedo;             // base_color times base_weight
    float mDiffuseRoughness;
    float mTableAlpha;
    float mOutScale;                     // ( 1 - E_s( mu_o ) ) / ( 1 - <E_s> )
    float mSpecularProbability;
    // The share of the diffuse body sent through to the back ( thin-walled subsurface: OpenPBR's
    // thin-walled subsurface is a diffuse transmission ). The body's albedo splits between the two
    // hemispheres, so it still reflects and transmits mAlbedo in all.
    float mDiffuseTransmission;
    float3 mFilm;// thin film ( weight, IOR, nm ), as OpenPbrApplyThinFilm takes it
    float4 mLambda;

    SampledSpectrum Specular( float3 wo, float3 wi ) {
        if ( !SameHemisphere( wo, wi ) || wo.z <= 0.0 ) {
            return SampledSpectrum( 0.0 );
        }
        float3 wm = wi + wo;
        if ( dot( wm, wm ) == 0.0 ) {
            return SampledSpectrum( 0.0 );
        }
        wm = normalize( wm );
        float cosTheta = abs( dot( wo, wm ) );
        SampledSpectrum F = OpenPbrApplyThinFilm( SampledSpectrum( FrDielectric( cosTheta, mEta ) ), mFilm, cosTheta,
                                                  SampledSpectrum( OpenPbrF0FromIor( mEta ) ), mLambda );
        return mSpecularColor * F * ( mDistribution.D( wm ) * OpenPbrSmithG2( mDistribution, wo, wi ) / ( 4.0 * wi.z * wo.z ) );
    }

    SampledSpectrum Diffuse( OpenPbrTableBindings tables, float3 wo, float3 wi ) {
        if ( wo.z <= 0.0 || wi.z == 0.0 || ( wi.z < 0.0 && mDiffuseTransmission <= 0.0 ) ) {
            return SampledSpectrum( 0.0 );
        }
        // Transmitted light leaves the back as the mirror of a reflected direction would.
        bool through = wi.z < 0.0;
        float3 w = through ? float3( wi.xy, -wi.z ) : wi;
        EonTerms terms = GetEonTerms( w.z, wo.z, dot( w, wo ), mDiffuseRoughness );
        SampledSpectrum eon = ( mAlbedo * terms.mSingle + EonMultipleAlbedo( mAlbedo, terms.mAverage ) * terms.mMultiple ) * kInvPi;
        float inScale = OpenPbrOpaqueDielectricEnergyComplement( tables, mEta, mTableAlpha, w.z );
        float side = through ? mDiffuseTransmission : 1.0 - mDiffuseTransmission;
        return eon * ( mOutScale * inScale * side );
    }

    SampledSpectrum f( OpenPbrTableBindings tables, float3 wo, float3 wi ) {
        return Specular( wo, wi ) + Diffuse( tables, wo, wi );
    }

    float PDF( float3 wo, float3 wi ) {
        if ( wo.z <= 0.0 || wi.z == 0.0 ) {
            return 0.0;
        }
        if ( wi.z < 0.0 ) {
            return ( 1.0 - mSpecularProbability ) * mDiffuseTransmission * -wi.z * kInvPi;
        }
        float3 wm = normalize( wo + wi );
        float specularPdf = mDistribution.PDF( wo, wm ) / ( 4.0 * abs( dot( wo, wm ) ) );
        return mSpecularProbability * specularPdf + ( 1.0 - mSpecularProbability ) * ( 1.0 - mDiffuseTransmission ) * wi.z * kInvPi;
    }

    BxDFSample Sample_f( OpenPbrTableBindings tables, float3 wo, float uc, float2 u ) {
        if ( wo.z <= 0.0 ) {
            return InvalidBxDFSample();
        }
        float3 wi;
        if ( uc < mSpecularProbability ) {
            // A reflection below the surface lies outside the lobe's support: reject it, as pbrt does.
            wi = Reflect( wo, mDistribution.Sample_wm( wo, u ) );
            if ( wi.z <= 0.0 ) {
                return InvalidBxDFSample();
            }
        }
        else {
            // Cosine-weighted ( Malley ): a uniform disk point lifted to the hemisphere, pdf mu / pi,
            // to the back for the transmitted share of the body.
            float remapped = ( uc - mSpecularProbability ) / max( 1.0 - mSpecularProbability, 1e-6 );
            float radius = sqrt( u.x );
            float phi = kTwoPi * u.y;
            float z = sqrt( max( 0.0, 1.0 - u.x ) );
            wi = float3( radius * cos( phi ), radius * sin( phi ), remapped < mDiffuseTransmission ? -z : z );
        }
        float pdf = PDF( wo, wi );
        if ( pdf <= 0.0 ) {
            return InvalidBxDFSample();
        }
        return MakeBxDFSample( f( tables, wo, wi ), wi, pdf, ( wi.z < 0.0 ? kBxDFTransmission : kBxDFReflection ) | kBxDFGlossy );
    }
};

/** Builds the base for a view direction. ior is specular_ior relative to the medium outside;
 *  albedo is base_color times base_weight. */
OpenPbrOpaqueDielectricBxDF MakeOpenPbrOpaqueDielectric( OpenPbrTableBindings tables, float3 wo, float roughness, float anisotropy,
                                                        float ior, float specularWeight, SampledSpectrum specularColor,
                                                        SampledSpectrum albedo, float diffuseRoughness ) {
    OpenPbrOpaqueDielectricBxDF base;
    float2 alpha = OpenPbrAnisotropicAlpha( roughness, anisotropy );
    base.mDistribution.mAlphaX = alpha.x;
    base.mDistribution.mAlphaY = alpha.y;
    base.mEta = OpenPbrApplySpecularWeightToIor( ior, specularWeight );
    base.mSpecularColor = specularColor;
    base.mAlbedo = albedo;
    base.mDiffuseRoughness = diffuseRoughness;
    base.mDiffuseTransmission = 0.0;
    base.mFilm = float3( 0.0 );
    base.mLambda = float4( 0.0 );
    base.mTableAlpha = max( roughness * roughness, OpenPbrMinimumAlpha );

    float outComplement = OpenPbrOpaqueDielectricEnergyComplement( tables, base.mEta, base.mTableAlpha, saturate( wo.z ) );
    float averageComplement = OpenPbrOpaqueDielectricAverageEnergyComplement( tables, base.mEta, base.mTableAlpha );
    base.mOutScale = outComplement / max( averageComplement, 1e-6 );

    // Estimated albedos: the interface reflects 1 - E_s( mu_o ) less than everything, the body at
    // most its colour of what passes.
    float specular = MaxComponent( specularColor ) * ( 1.0 - outComplement );
    float diffuse = MaxComponent( albedo ) * outComplement;
    base.mSpecularProbability = specular + diffuse > 0.0 ? specular / ( specular + diffuse ) : 1.0;
    return base;
}
