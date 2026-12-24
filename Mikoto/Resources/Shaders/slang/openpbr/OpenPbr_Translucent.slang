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

// OpenPBR's translucent base ( transmission_weight ): a rough GGX dielectric interface that reflects
// and refracts, plus the lobe that returns the energy single scattering loses, both after Adobe's
// openpbr-bsdf. Directions are in the local frame; wo may lie on either side ( leaving the medium
// swaps the indices ). f excludes the cosine.
// https://academysoftwarefoundation.github.io/OpenPBR/#model/basesubstrate/translucentbase

#include "OpenPbr_Dielectric.slang"

/** With eta' the index ratio across the interface along the light's path ( eta entering, 1 / eta
 *  leaving ) and the generalized half vector wm = normalize( wo + eta' wi ) ( pbrt 9.7.3 ):
 *
 *    f_r  = specular_color D( wm ) G1 G1 F / ( 4 mu_o mu_i )
 *    f_t  = tint D( wm ) G1 G1 ( 1 - F ) |wi.wm wo.wm| / ( mu_o mu_i ( wi.wm + wo.wm / eta' )^2 ) [ / eta'^2 for radiance ]
 *    f_ms = ( 1 - E( mu_o ) ) ( 1 - E'( mu_i ) ) / ( pi ( 1 - <E'> ) ) times r on the reflected side and
 *           1 - r on the transmitted side, scaled by specular_color or the tint
 *
 *  E is the ideal ( reflecting and transmitting ) dielectric's directional albedo for the side
 *  each direction lies on, r the share of the compensated energy that reflects ( the tables'
 *  reflection ratio ). A white interface then conserves energy: what reflects and what transmits
 *  add to one. Radiance compresses by eta'^2 crossing into a denser medium ( pbrt 9.5.2 ); importance
 *  does not, which is what the energy check counts. */
struct OpenPbrTranslucentBxDF {
    TrowbridgeReitzDistribution mDistribution;
    float mEta;                    // inside over outside, specular_weight applied
    SampledSpectrum mSpecularColor;// tints reflection
    SampledSpectrum mTint;         // tints transmission ( transmission_color at depth zero )
    float mTableAlpha;
    float mViewComplement;         // 1 - E( mu_o ) on wo's side
    float mReflectionRatio;        // r for wo's side
    float mMultipleProbability;    // chance of sampling the compensation lobe
    float3 mFilm;                  // thin film ( weight, IOR, nm ) on the outside of the interface
    float4 mLambda;

    // The relative index seen from a direction's side: eta from outside, 1 / eta from inside.
    float SideEta( float cosTheta ) {
        return cosTheta > 0.0 ? mEta : 1.0 / mEta;
    }

    bool HalfVector( float3 wo, float3 wi, out float3 wm, out float etap ) {
        bool reflect = wi.z * wo.z > 0.0;
        etap = reflect ? 1.0 : SideEta( wo.z );
        wm = wi * etap + wo;
        if ( wi.z == 0.0 || wo.z == 0.0 || dot( wm, wm ) == 0.0 ) {
            return false;
        }
        wm = normalize( wm );
        wm = wm.z < 0.0 ? -wm : wm;
        return dot( wm, wi ) * wi.z >= 0.0 && dot( wm, wo ) * wo.z >= 0.0;
    }

    SampledSpectrum Single( float3 wo, float3 wi, uint mode ) {
        float3 wm;
        float etap;
        if ( !HalfVector( wo, wi, wm, etap ) ) {
            return SampledSpectrum( 0.0 );
        }
        // The film lies on the outside: light arriving from inside sees the bare interface.
        float cosTheta = dot( wo, wm );
        SampledSpectrum F = SampledSpectrum( FrDielectric( cosTheta, mEta ) );
        if ( cosTheta > 0.0 ) {
            F = OpenPbrApplyThinFilm( F, mFilm, cosTheta, SampledSpectrum( OpenPbrF0FromIor( mEta ) ), mLambda );
        }
        float G = OpenPbrSmithG2( mDistribution, wo, wi );
        if ( wi.z * wo.z > 0.0 ) {
            return mSpecularColor * F * ( mDistribution.D( wm ) * G / abs( 4.0 * wi.z * wo.z ) );
        }
        float denominator = dot( wi, wm ) + dot( wo, wm ) / etap;
        denominator = denominator * denominator * wi.z * wo.z;
        SampledSpectrum ft = ( 1.0 - F ) * ( mDistribution.D( wm ) * G * abs( dot( wi, wm ) * dot( wo, wm ) / denominator ) );
        return mTint * ( mode == kTransportRadiance ? ft / ( etap * etap ) : ft );
    }

    float SinglePdf( float3 wo, float3 wi ) {
        float3 wm;
        float etap;
        if ( !HalfVector( wo, wi, wm, etap ) ) {
            return 0.0;
        }
        float R = FrDielectric( dot( wo, wm ), mEta );
        if ( wi.z * wo.z > 0.0 ) {
            return mDistribution.PDF( wo, wm ) / ( 4.0 * abs( dot( wo, wm ) ) ) * R;
        }
        float denominator = dot( wi, wm ) + dot( wo, wm ) / etap;
        return mDistribution.PDF( wo, wm ) * abs( dot( wi, wm ) ) / ( denominator * denominator ) * ( 1.0 - R );
    }

    SampledSpectrum Multiple( OpenPbrTableBindings tables, float3 wo, float3 wi ) {
        if ( mTableAlpha < OpenPbrMinimumCompensatedAlpha || wi.z == 0.0 ) {
            return SampledSpectrum( 0.0 );
        }
        bool reflected = wi.z * wo.z > 0.0;
        // The light direction's side as seen from wo's frame: reflected stays, transmitted crosses.
        float eta = reflected ? SideEta( wo.z ) : 1.0 / SideEta( wo.z );
        float mu = abs( wi.z );
        float ratio = reflected ? mReflectionRatio : 1.0 - mReflectionRatio;
        float factor = mViewComplement * OpenPbrIdealDielectricEnergyComplement( tables, eta, mTableAlpha, mu ) /
                       max( OpenPbrIdealDielectricAverageEnergyComplement( tables, eta, mTableAlpha ), 1e-6 ) * ratio;
        factor = min( factor, 1.0 / mu );
        return ( reflected ? mSpecularColor : mTint ) * ( factor * kInvPi );
    }

    SampledSpectrum f( OpenPbrTableBindings tables, float3 wo, float3 wi, uint mode = kTransportRadiance ) {
        return Single( wo, wi, mode ) + Multiple( tables, wo, wi );
    }

    float MultiplePdf( float3 wo, float3 wi ) {
        if ( mTableAlpha < OpenPbrMinimumCompensatedAlpha || wi.z == 0.0 ) {
            return 0.0;
        }
        return ( wi.z * wo.z > 0.0 ? mReflectionRatio : 1.0 - mReflectionRatio ) / kTwoPi;
    }

    float PDF( float3 wo, float3 wi ) {
        return ( 1.0 - mMultipleProbability ) * SinglePdf( wo, wi ) + mMultipleProbability * MultiplePdf( wo, wi );
    }

    BxDFSample Sample_f( OpenPbrTableBindings tables, float3 wo, float uc, float2 u, uint mode = kTransportRadiance ) {
        if ( wo.z == 0.0 ) {
            return InvalidBxDFSample();
        }
        float3 wi;
        float side = wo.z > 0.0 ? 1.0 : -1.0;
        if ( uc < mMultipleProbability ) {
            // Uniform over the hemisphere on the side the tables' ratio picks.
            float pick = uc / max( mMultipleProbability, 1e-6 );
            float z = u.x * ( pick < mReflectionRatio ? side : -side );
            float radius = sqrt( max( 0.0, 1.0 - z * z ) );
            float phi = kTwoPi * u.y;
            wi = float3( radius * cos( phi ), radius * sin( phi ), z );
        }
        else {
            float pick = ( uc - mMultipleProbability ) / max( 1.0 - mMultipleProbability, 1e-6 );
            // Visible normals are sampled for wo's side; the normal keeps z > 0, so a negative
            // wo . wm tells the Fresnel term and Refract that light leaves the medium.
            float3 wm = mDistribution.Sample_wm( wo * side, u );
            float R = FrDielectric( dot( wo, wm ), mEta );
            bool reflect = pick < R;
            if ( reflect ) {
                wi = Reflect( wo, wm );
            }
            else {
                float etap;
                if ( !Refract( wo, wm, mEta, etap, wi ) ) {
                    return InvalidBxDFSample();
                }
            }

            // A visible normal can still send the reflection below the surface or the refraction
            // back above it. Such directions have no single-scattering density ( SinglePdf is zero
            // there ), so keeping them would weight them by the other lobe's pdf alone and bias the
            // estimate up; pbrt rejects them the same way.
            if ( SameHemisphere( wo, wi ) != reflect || SinglePdf( wo, wi ) <= 0.0 ) {
                return InvalidBxDFSample();
            }
        }
        float pdf = PDF( wo, wi );
        if ( pdf <= 0.0 ) {
            return InvalidBxDFSample();
        }
        bool transmitted = wi.z * wo.z < 0.0;
        return MakeBxDFSample( f( tables, wo, wi, mode ), wi, pdf, ( transmitted ? kBxDFTransmission : kBxDFReflection ) | kBxDFGlossy,
                               transmitted ? SideEta( wo.z ) : 1.0 );
    }
};

OpenPbrTranslucentBxDF MakeOpenPbrTranslucent( OpenPbrTableBindings tables, float3 wo, float roughness, float anisotropy, float eta,
                                              SampledSpectrum specularColor, SampledSpectrum tint ) {
    OpenPbrTranslucentBxDF base;
    float2 alpha = OpenPbrAnisotropicAlpha( roughness, anisotropy );
    base.mDistribution.mAlphaX = alpha.x;
    base.mDistribution.mAlphaY = alpha.y;
    base.mEta = eta;
    base.mSpecularColor = specularColor;
    base.mTint = tint;
    base.mTableAlpha = roughness * roughness;
    base.mFilm = float3( 0.0 );
    base.mLambda = float4( 0.0 );

    bool compensated = base.mTableAlpha >= OpenPbrMinimumCompensatedAlpha;
    float sideEta = base.SideEta( wo.z );
    base.mViewComplement = compensated ? OpenPbrIdealDielectricEnergyComplement( tables, sideEta, base.mTableAlpha, abs( wo.z ) ) : 0.0;
    base.mReflectionRatio = compensated ? OpenPbrIdealDielectricReflectionRatio( tables, sideEta, base.mTableAlpha ) : 0.0;

    // The single lobe carries about E( mu_o ), the compensation 1 - E( mu_o ).
    float single = 1.0 - base.mViewComplement;
    base.mMultipleProbability = base.mViewComplement / max( single + base.mViewComplement, 1e-6 );
    return base;
}

/** A thin-walled translucent base ( geometry_thin_walled ): the surface is a slab of no thickness,
 *  so light crossing it leaves on the other side along the mirrored reflection instead of bending.
 *  Summing the slab's internal bounces with one interface's Fresnel F ( pbrt 9.5.1 ):
 *
 *    R_slab = F + ( 1 - F )^2 F / ( 1 - F^2 ) = 2F / ( 1 + F ),   T_slab = 1 - R_slab = ( 1 - F ) / ( 1 + F )
 *
 *  Both lobes share the GGX microfacets; the transmitted one is the reflection mirrored through the
 *  surface ( wi.z flipped ), as Adobe's thin-wall specular transmission lobe is. Since R_slab + T_slab
 *  is one per microfacet, the pair loses what a white metal loses, so the metal's tables give the
 *  compensation, split by the slab's reflectance at the view angle. */
struct OpenPbrThinWalledBxDF {
    TrowbridgeReitzDistribution mDistribution;
    float mEta;
    SampledSpectrum mSpecularColor;
    SampledSpectrum mTint;
    float mTableAlpha;
    float mViewComplement;  // 1 - E_metal( mu_o )
    float mAverageComplement;
    float mViewReflectance; // R_slab at the view, splitting the compensation
    float mMultipleProbability;

    float SlabReflectance( float cosTheta ) {
        float F = FrDielectric( abs( cosTheta ), mEta );
        return 2.0 * F / ( 1.0 + F );
    }

    // Seen from wo's side: wi as it would leave by reflection.
    float3 Mirrored( float3 wo, float3 wi ) {
        return wi.z * wo.z < 0.0 ? float3( wi.x, wi.y, -wi.z ) : wi;
    }

    SampledSpectrum Single( float3 wo, float3 wi ) {
        float3 wr = Mirrored( wo, wi );
        if ( wr.z * wo.z <= 0.0 ) {
            return SampledSpectrum( 0.0 );
        }
        float3 wm = normalize( wr + wo );
        float R = SlabReflectance( dot( wo, wm ) );
        float value = mDistribution.D( wm ) * OpenPbrSmithG2( mDistribution, wo, wr ) / abs( 4.0 * wr.z * wo.z );
        return wi.z * wo.z > 0.0 ? mSpecularColor * ( value * R ) : mTint * ( value * ( 1.0 - R ) );
    }

    SampledSpectrum Multiple( OpenPbrTableBindings tables, float3 wo, float3 wi ) {
        if ( mTableAlpha < OpenPbrMinimumCompensatedAlpha || wi.z == 0.0 ) {
            return SampledSpectrum( 0.0 );
        }
        float mu = abs( wi.z );
        float factor = min( mViewComplement * OpenPbrIdealMetalEnergyComplement( tables, mTableAlpha, mu ) / max( mAverageComplement, 1e-6 ), 1.0 / mu );
        return wi.z * wo.z > 0.0 ? mSpecularColor * ( factor * mViewReflectance * kInvPi ) : mTint * ( factor * ( 1.0 - mViewReflectance ) * kInvPi );
    }

    SampledSpectrum f( OpenPbrTableBindings tables, float3 wo, float3 wi ) {
        return Single( wo, wi ) + Multiple( tables, wo, wi );
    }

    float PDF( float3 wo, float3 wi ) {
        float3 wr = Mirrored( wo, wi );
        float single = 0.0;
        if ( wr.z * wo.z > 0.0 ) {
            float3 wm = normalize( wr + wo );
            wm = wm.z < 0.0 ? -wm : wm;
            float R = SlabReflectance( dot( wo, wm ) );
            single = mDistribution.PDF( wo, wm ) / ( 4.0 * abs( dot( wo, wm ) ) ) * ( wi.z * wo.z > 0.0 ? R : 1.0 - R );
        }
        float multiple = mTableAlpha >= OpenPbrMinimumCompensatedAlpha && wi.z != 0.0
                             ? ( wi.z * wo.z > 0.0 ? mViewReflectance : 1.0 - mViewReflectance ) / kTwoPi
                             : 0.0;
        return ( 1.0 - mMultipleProbability ) * single + mMultipleProbability * multiple;
    }

    BxDFSample Sample_f( OpenPbrTableBindings tables, float3 wo, float uc, float2 u ) {
        if ( wo.z == 0.0 ) {
            return InvalidBxDFSample();
        }
        float side = wo.z > 0.0 ? 1.0 : -1.0;
        float3 wi;
        if ( uc < mMultipleProbability ) {
            float pick = uc / max( mMultipleProbability, 1e-6 );
            float z = u.x * ( pick < mViewReflectance ? side : -side );
            float radius = sqrt( max( 0.0, 1.0 - z * z ) );
            float phi = kTwoPi * u.y;
            wi = float3( radius * cos( phi ), radius * sin( phi ), z );
        }
        else {
            float pick = ( uc - mMultipleProbability ) / max( 1.0 - mMultipleProbability, 1e-6 );
            float3 wm = mDistribution.Sample_wm( wo * side, u );
            wi = Reflect( wo, wm );
            if ( wi.z * wo.z <= 0.0 ) {
                return InvalidBxDFSample();
            }
            if ( pick >= SlabReflectance( dot( wo, wm ) ) ) {
                wi.z = -wi.z;
            }
        }
        float pdf = PDF( wo, wi );
        if ( pdf <= 0.0 ) {
            return InvalidBxDFSample();
        }
        bool transmitted = wi.z * wo.z < 0.0;
        return MakeBxDFSample( f( tables, wo, wi ), wi, pdf, ( transmitted ? kBxDFTransmission : kBxDFReflection ) | kBxDFGlossy );
    }
};

OpenPbrThinWalledBxDF MakeOpenPbrThinWalled( OpenPbrTableBindings tables, float3 wo, float roughness, float anisotropy, float eta,
                                            SampledSpectrum specularColor, SampledSpectrum tint ) {
    OpenPbrThinWalledBxDF slab;
    float2 alpha = OpenPbrAnisotropicAlpha( roughness, anisotropy );
    slab.mDistribution.mAlphaX = alpha.x;
    slab.mDistribution.mAlphaY = alpha.y;
    slab.mEta = eta;
    slab.mSpecularColor = specularColor;
    slab.mTint = tint;
    slab.mTableAlpha = roughness * roughness;
    bool compensated = slab.mTableAlpha >= OpenPbrMinimumCompensatedAlpha;
    slab.mViewComplement = compensated ? OpenPbrIdealMetalEnergyComplement( tables, slab.mTableAlpha, abs( wo.z ) ) : 0.0;
    slab.mAverageComplement = compensated ? OpenPbrIdealMetalAverageEnergyComplement( tables, slab.mTableAlpha ) : 1.0;
    slab.mViewReflectance = slab.SlabReflectance( wo.z );
    slab.mMultipleProbability = slab.mViewComplement;
    return slab;
}
