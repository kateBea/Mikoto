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

// Basic BxDFs after PBRT v4, chapter 9: diffuse ( 9.2 ), conductor ( 9.5 ), dielectric ( 9.7 ) and
// thin dielectric ( 9.5.1 ). Each works in the local shading frame ( z = shading normal ) and offers
// PBRT's three operations:
//
//   f( wo, wi )                 the BxDF value
//   Sample_f( wo, uc, u )       a direction wi with f( wo, wi ) and its pdf
//   PDF( wo, wi )               the solid-angle density Sample_f would produce wi with
//
// wo points away from the surface towards the previous vertex; wi towards the next. Light carries
// radiance from wi to wo ( TransportMode::Radiance ), which divides refracted radiance by eta^2.
// Values are SampledSpectrum: one per wavelength of the path ( Spectrum.slang ).

#pragma once

#include "Scattering.slang"

// glTF's coloured interface reflectance ( see DielectricReflectance ).
#include "../base/Specular_Helpers.slang"
#include "../base/Iridescence_Helpers.slang"
#include "../base/EonDiffuse_Helpers.slang"

// BxDFFlags ( 9.1.2 ).
static const uint kBxDFReflection = 1u << 0;
static const uint kBxDFTransmission = 1u << 1;
static const uint kBxDFDiffuse = 1u << 2;
static const uint kBxDFGlossy = 1u << 3;
static const uint kBxDFSpecular = 1u << 4;

// TransportMode ( 9.5.2 ): radiance flows from wi to wo; importance flows the other way, as when a
// layered BxDF samples its exit interface from the light's side. Only refraction differs: radiance
// is compressed by eta'^2 when entering a denser medium, importance is not.
static const uint kTransportRadiance = 0;
static const uint kTransportImportance = 1;

// BxDFReflTransFlags: which halves of the sphere Sample_f may return.
static const uint kSampleReflection = 1u << 0;
static const uint kSampleTransmission = 1u << 1;
static const uint kSampleAll = kSampleReflection | kSampleTransmission;

struct BxDFSample {
    SampledSpectrum mF;
    float3 mWi;
    float mPdf;
    uint mFlags;
    float mEta;              // relative index crossed by a transmission, 1 otherwise
    bool mPdfIsProportional; // the pdf is only proportional to the true density ( layered BxDFs )

    bool IsSpecular() { return ( mFlags & kBxDFSpecular ) != 0; }
    bool IsTransmission() { return ( mFlags & kBxDFTransmission ) != 0; }
};

BxDFSample InvalidBxDFSample() {
    BxDFSample sample = ( BxDFSample )0;
    sample.mEta = 1.0;
    return sample;
}

BxDFSample MakeBxDFSample( SampledSpectrum f, float3 wi, float pdf, uint flags, float eta = 1.0 ) {
    BxDFSample sample;
    sample.mF = f;
    sample.mWi = wi;
    sample.mPdf = pdf;
    sample.mFlags = flags;
    sample.mEta = eta;
    sample.mPdfIsProportional = false;
    return sample;
}

static const float kPiOver4 = kPi / 4.0;
static const float kPiOver2 = kPi / 2.0;

// The operations every BxDF offers; layered BxDFs ( Layered.slang ) are generic over it.
interface IBxDF {
    uint Flags();
    SampledSpectrum f( float3 wo, float3 wi, uint mode );
    BxDFSample Sample_f( float3 wo, float uc, float2 u, uint mode, uint sampleFlags );
    float PDF( float3 wo, float3 wi, uint mode, uint sampleFlags );
};

static const float kRgbAverageWeight = 1.0 / 3.0;

float AverageRgb( float3 value ) {
    return ( value.x + value.y + value.z ) * kRgbAverageWeight;
}

/** KHR_materials_iridescence's thin film over a substrate of normal reflectance F0 ( Belcour and
 *  Barla 2017 ), at each wavelength of the path. The Airy sum of the film's reflections is
 *
 *    R( lambda ) = R12 + T121^2 R23 / ( 1 - R12 R23 ) + sum_m 2 C_m cos( m ( 2 pi OPD / lambda + phi ) ),
 *    C_m = ( T121^2 R23 / ( 1 - R12 R23 ) - T121 ) ( R12 R23 )^( m / 2 ),   OPD = 2 eta_film d cos theta_film
 *
 *  with the interfaces, phase shifts phi and interference orders of EvaluateThinFilmFresnel, whose
 *  RGB version integrates the same cosines against the colour matching functions. RGB rendering
 *  ( lambda = 0 ) uses that version. */
SampledSpectrum EvaluateThinFilm( float3 film, float cosine, SampledSpectrum baseF0, float4 lambda ) {
    if ( lambda.x <= 0.0 ) {
        return RgbLanes( EvaluateThinFilmFresnel( 1.0, film.y, cosine, film.z, baseF0.xyz ) );
    }

    float outsideIOR = 1.0;
    float thickness = film.z;
    float filmIOR = lerp( outsideIOR, film.y, smoothstep( 0.0, kIridescenceVanishingFilmThickness, thickness ) );
    float indexRatio = outsideIOR / filmIOR;
    float cosineFilmSquared = 1.0 - indexRatio * indexRatio * ( 1.0 - cosine * cosine );

    if ( cosineFilmSquared < 0.0 ) {
        return SampledSpectrum( 1.0 );
    }

    float cosineFilm = sqrt( cosineFilmSquared );
    float interfaceRatio = ( filmIOR - outsideIOR ) / ( filmIOR + outsideIOR );
    float interfaceF0 = interfaceRatio * interfaceRatio;
    float firstReflection = interfaceF0 + ( 1.0 - interfaceF0 ) * pow( 1.0 - cosine, 5.0 );
    float transmission = 1.0 - firstReflection;
    float returningPhase = filmIOR < outsideIOR ? 0.0 : kPi;

    // The substrate's index from its F0 at each wavelength, as the RGB version does per channel.
    SampledSpectrum rootF0 = sqrt( clamp( baseF0, 0.0, kIridescenceMaximumF0 ) );
    SampledSpectrum substrateIOR = ( 1.0 + rootF0 ) / ( 1.0 - rootF0 );
    SampledSpectrum substrateRatio = ( substrateIOR - filmIOR ) / ( substrateIOR + filmIOR );
    SampledSpectrum substrateF0 = substrateRatio * substrateRatio;
    SampledSpectrum secondReflection = substrateF0 + ( 1.0 - substrateF0 ) * pow( 1.0 - cosineFilm, 5.0 );
    SampledSpectrum phaseShift = returningPhase + select( substrateIOR < filmIOR, SampledSpectrum( kPi ), SampledSpectrum( 0.0 ) );
    float opticalPathDifference = 2.0 * filmIOR * thickness * cosineFilm;
    SampledSpectrum phase = kTwoPi * opticalPathDifference / lambda + phaseShift;

    SampledSpectrum interfaceProduct = clamp( firstReflection * secondReflection, kIridescenceMinimumInterfaceProduct, kIridescenceMaximumF0 );
    SampledSpectrum rootProduct = sqrt( interfaceProduct );
    SampledSpectrum multipleReflection = transmission * transmission * secondReflection / ( 1.0 - interfaceProduct );
    SampledSpectrum reflectance = firstReflection + multipleReflection;
    SampledSpectrum amplitude = multipleReflection - transmission;

    for ( uint order = 1; order <= kIridescenceInterferenceOrders; ++order ) {
        amplitude *= rootProduct;
        reflectance += 2.0 * amplitude * cos( float( order ) * phase );
    }

    return max( reflectance, 0.0 );
}

/** Reflectance R of a dielectric interface and the fraction T it transmits. PBRT's dielectric
 *  ( 9.3 ) reflects the exact Fresnel term and transmits T = 1 - R. glTF extensions colour R:
 *
 *    KHR_materials_specular       R = F0 + ( F90 - F0 )( 1 - |cos theta| )^5,   F0 = interface F0 * colour * strength, F90 = strength
 *    KHR_materials_iridescence    R = lerp( R, R_film, factor ), R_film the thin film's interference reflectance
 *    KHR_materials_transmission   T = ( 1 - R ) * transmission
 *
 *  R and T are per wavelength and R + T <= 1 at every one, so energy is conserved. Total internal
 *  reflection stays exact ( R = 1 ). Sampling picks reflection or transmission by the averages
 *  over the wavelengths; the throughput keeps the colour. */
struct DielectricReflectance {
    SampledSpectrum mSpecularF0;
    float mSpecularF90;
    bool mHasSpecular;
    float3 mFilm;                 // factor, film IOR, film thickness ( nm ); a zero factor disables the film
    SampledSpectrum mFilmF0;      // substrate F0 under the film
    float mTransmission;
    float4 mLambda;               // the path's wavelengths for the film; zero when rendering RGB
    float4 mAverageWeights;       // SampledWavelengths::AverageWeights

    SampledSpectrum R( float cosTheta, float eta ) {
        float exact = FrDielectric( cosTheta, eta );

        if ( exact >= 1.0 || ( !mHasSpecular && mFilm.x <= 0.0 ) ) {
            return SampledSpectrum( exact );
        }

        // Schlick with an explicit grazing value ( GetSpecularFresnel ) at each wavelength.
        SampledSpectrum reflectance = mHasSpecular ? mSpecularF0 + ( mSpecularF90 - mSpecularF0 ) * pow( 1.0 - saturate( abs( cosTheta ) ), 5.0 )
                                                   : SampledSpectrum( exact );

        if ( mFilm.x > 0.0 ) {
            SampledSpectrum film = EvaluateThinFilm( mFilm, abs( cosTheta ), mFilmF0, mLambda );
            reflectance = saturate( lerp( reflectance, film, mFilm.x ) );
        }

        return reflectance;
    }

    SampledSpectrum T( SampledSpectrum reflectance ) {
        return ( 1.0 - reflectance ) * mTransmission;
    }

    float Average( SampledSpectrum value ) {
        return dot( value, mAverageWeights );
    }
};

// PBRT's dielectric: exact Fresnel, everything not reflected is transmitted.
DielectricReflectance ExactDielectricReflectance( SampledWavelengths lambda ) {
    DielectricReflectance reflectance = ( DielectricReflectance )0;
    reflectance.mTransmission = 1.0;
    reflectance.mLambda = lambda.IsSpectral() ? lambda.mLambda : float4( 0.0 );
    reflectance.mAverageWeights = lambda.AverageWeights();
    return reflectance;
}

// Concentric mapping of the unit square to the unit disk ( Shirley-Chiu, A.5.1 ).
float2 SampleUniformDiskConcentric( float2 u ) {
    float2 offset = 2.0 * u - 1.0;

    if ( all( offset == 0.0 ) ) {
        return float2( 0.0 );
    }

    bool horizontal = abs( offset.x ) > abs( offset.y );
    float radius = horizontal ? offset.x : offset.y;
    float theta = horizontal ? kPiOver4 * ( offset.y / offset.x ) : kPiOver2 - kPiOver4 * ( offset.x / offset.y );
    return radius * float2( cos( theta ), sin( theta ) );
}

// Malley's method ( A.5.3 ): disk points lifted to the hemisphere are cosine distributed,
// p( w ) = cos theta / pi.
float3 SampleCosineHemisphere( float2 u ) {
    float2 d = SampleUniformDiskConcentric( u );
    return float3( d, sqrt( max( 0.0, 1.0 - dot( d, d ) ) ) );
}

float CosineHemispherePDF( float cosTheta ) {
    return cosTheta * kInvPi;
}

/** Diffuse reflection on the side of wo: Lambert ( 9.2 ), f = R / pi, or with a roughness the
 *  energy-preserving Oren-Nayar model ( EonDiffuse_Helpers.slang, OpenPBR's base_diffuse_roughness ).
 *  Both sample the cosine-weighted hemisphere: EON's directional albedo stays close to flat, so the
 *  paper's clipped LTC sampling would only lower variance a little. */
struct DiffuseBxDF : IBxDF {
    SampledSpectrum mR;
    float mRoughness;

    uint Flags() { return any( mR > 0.0 ) ? kBxDFReflection | kBxDFDiffuse : 0u; }

    SampledSpectrum f( float3 wo, float3 wi, uint mode = kTransportRadiance ) {
        if ( !SameHemisphere( wo, wi ) ) {
            return SampledSpectrum( 0.0 );
        }

        if ( mRoughness <= 0.0 ) {
            return mR * kInvPi;
        }

        // The shading frame is shared by both directions, so dot( wi, wo ) is unchanged by flipping both to +z.
        return EvaluateEon( mR, mRoughness, AbsCosTheta( wi ), AbsCosTheta( wo ), dot( wi, wo ) );
    }

    BxDFSample Sample_f( float3 wo, float uc, float2 u, uint mode = kTransportRadiance, uint sampleFlags = kSampleAll ) {
        if ( ( sampleFlags & kSampleReflection ) == 0 ) {
            return InvalidBxDFSample();
        }

        float3 wi = SampleCosineHemisphere( u );
        wi.z = wo.z < 0.0 ? -wi.z : wi.z;
        return MakeBxDFSample( f( wo, wi, mode ), wi, CosineHemispherePDF( AbsCosTheta( wi ) ), kBxDFReflection | kBxDFDiffuse );
    }

    float PDF( float3 wo, float3 wi, uint mode = kTransportRadiance, uint sampleFlags = kSampleAll ) {
        if ( ( sampleFlags & kSampleReflection ) == 0 || !SameHemisphere( wo, wi ) ) {
            return 0.0;
        }

        return CosineHemispherePDF( AbsCosTheta( wi ) );
    }
};

/** Conductor ( 9.5 ): Fresnel of the complex index eta + i k over a Trowbridge-Reitz surface,
 *
 *    f( wo, wi ) = D( wm ) F( wo . wm ) G( wo, wi ) / ( 4 cos theta_o cos theta_i ),   wm = normalize( wo + wi )
 *
 *  sampled through visible normals: p( wi ) = D_wo( wm ) / ( 4 |wo . wm| ). Effectively smooth
 *  surfaces reflect specularly: f = F( cos theta ) / |cos theta_i| in the mirror direction. */
struct ConductorBxDF : IBxDF {
    TrowbridgeReitzDistribution mDistribution;
    SampledSpectrum mEta;
    SampledSpectrum mK;

    // KHR_materials_iridescence over the metal: the Fresnel term blends towards the thin film's
    // reflectance over a substrate of F0 mFilmF0 by the factor mFilm.x ( film IOR .y, thickness .z in nm ).
    float3 mFilm;
    SampledSpectrum mFilmF0;
    float4 mLambda; // the path's wavelengths for the film; zero when rendering RGB

    SampledSpectrum Fresnel( float cosTheta ) {
        SampledSpectrum F = FrComplex( cosTheta, mEta, mK );
        return mFilm.x > 0.0 ? lerp( F, EvaluateThinFilm( mFilm, cosTheta, mFilmF0, mLambda ), mFilm.x ) : F;
    }

    uint Flags() {
        return mDistribution.EffectivelySmooth() ? kBxDFReflection | kBxDFSpecular : kBxDFReflection | kBxDFGlossy;
    }

    SampledSpectrum f( float3 wo, float3 wi, uint mode = kTransportRadiance ) {
        if ( !SameHemisphere( wo, wi ) || mDistribution.EffectivelySmooth() ) {
            return SampledSpectrum( 0.0 );
        }

        float cosTheta_o = AbsCosTheta( wo );
        float cosTheta_i = AbsCosTheta( wi );
        float3 wm = wi + wo;

        if ( cosTheta_i == 0.0 || cosTheta_o == 0.0 || dot( wm, wm ) == 0.0 ) {
            return SampledSpectrum( 0.0 );
        }

        wm = normalize( wm );
        SampledSpectrum F = Fresnel( abs( dot( wo, wm ) ) );
        return mDistribution.D( wm ) * F * mDistribution.G( wo, wi ) / ( 4.0 * cosTheta_i * cosTheta_o );
    }

    BxDFSample Sample_f( float3 wo, float uc, float2 u, uint mode = kTransportRadiance, uint sampleFlags = kSampleAll ) {
        if ( ( sampleFlags & kSampleReflection ) == 0 ) {
            return InvalidBxDFSample();
        }

        if ( mDistribution.EffectivelySmooth() ) {
            float3 wi = float3( -wo.x, -wo.y, wo.z );
            SampledSpectrum F = Fresnel( AbsCosTheta( wi ) ) / AbsCosTheta( wi );
            return MakeBxDFSample( F, wi, 1.0, kBxDFReflection | kBxDFSpecular );
        }

        if ( wo.z == 0.0 ) {
            return InvalidBxDFSample();
        }

        float3 wm = mDistribution.Sample_wm( wo, u );
        float3 wi = Reflect( wo, wm );

        if ( !SameHemisphere( wo, wi ) ) {
            return InvalidBxDFSample();
        }

        float pdf = mDistribution.PDF( wo, wm ) / ( 4.0 * abs( dot( wo, wm ) ) );
        return MakeBxDFSample( f( wo, wi ), wi, pdf, kBxDFReflection | kBxDFGlossy );
    }

    float PDF( float3 wo, float3 wi, uint mode = kTransportRadiance, uint sampleFlags = kSampleAll ) {
        if ( ( sampleFlags & kSampleReflection ) == 0 || !SameHemisphere( wo, wi ) || mDistribution.EffectivelySmooth() ) {
            return 0.0;
        }

        float3 wm = wo + wi;

        if ( dot( wm, wm ) == 0.0 ) {
            return 0.0;
        }

        wm = normalize( wm );
        wm = wm.z < 0.0 ? -wm : wm;
        return mDistribution.PDF( wo, wm ) / ( 4.0 * abs( dot( wo, wm ) ) );
    }
};

/** Dielectric interface ( 9.7 ) with relative index eta ( inside over outside ). Reflection and
 *  transmission are chosen in proportion to Fresnel R and T = 1 - R. Rough interfaces use the
 *  generalised half vector ( 9.7.3 ),
 *
 *    wm = normalize( eta' wi + wo ),   eta' = 1 for reflection, eta or 1 / eta for transmission
 *
 *    f_r = D( wm ) F G / |4 cos theta_i cos theta_o|
 *    f_t = D( wm ) ( 1 - F ) G |( wi . wm )( wo . wm ) / ( cos theta_i cos theta_o ( wi . wm + wo . wm / eta' )^2 )| / eta'^2
 *
 *  and the transmitted pdf carries the Jacobian dwm / dwi = |wi . wm| / ( wi . wm + wo . wm / eta' )^2. */
struct DielectricBxDF : IBxDF {
    TrowbridgeReitzDistribution mDistribution;
    float mEta;
    DielectricReflectance mReflectance;

    uint Flags() {
        uint flags = mEta == 1.0 ? kBxDFTransmission : ( kBxDFReflection | kBxDFTransmission );
        return flags | ( mDistribution.EffectivelySmooth() ? kBxDFSpecular : kBxDFGlossy );
    }

    // The half vector of wo and wi for this interface, facing +z; false when the pair cannot be
    // produced by any microfacet ( back-facing on either side ).
    bool GeneralizedHalfVector( float3 wo, float3 wi, out float3 wm, out float etap ) {
        float cosTheta_o = CosTheta( wo );
        float cosTheta_i = CosTheta( wi );
        bool reflect = cosTheta_i * cosTheta_o > 0.0;
        etap = reflect ? 1.0 : ( cosTheta_o > 0.0 ? mEta : 1.0 / mEta );
        wm = wi * etap + wo;

        if ( cosTheta_i == 0.0 || cosTheta_o == 0.0 || dot( wm, wm ) == 0.0 ) {
            return false;
        }

        wm = normalize( wm );
        wm = wm.z < 0.0 ? -wm : wm;
        return dot( wm, wi ) * cosTheta_i >= 0.0 && dot( wm, wo ) * cosTheta_o >= 0.0;
    }

    SampledSpectrum f( float3 wo, float3 wi, uint mode = kTransportRadiance ) {
        if ( mEta == 1.0 || mDistribution.EffectivelySmooth() ) {
            return SampledSpectrum( 0.0 );
        }

        float3 wm;
        float etap;

        if ( !GeneralizedHalfVector( wo, wi, wm, etap ) ) {
            return SampledSpectrum( 0.0 );
        }

        float cosTheta_o = CosTheta( wo );
        float cosTheta_i = CosTheta( wi );
        SampledSpectrum R = mReflectance.R( dot( wo, wm ), mEta );

        if ( cosTheta_i * cosTheta_o > 0.0 ) {
            return mDistribution.D( wm ) * mDistribution.G( wo, wi ) * R / abs( 4.0 * cosTheta_i * cosTheta_o );
        }

        float denominator = dot( wi, wm ) + dot( wo, wm ) / etap;
        denominator = denominator * denominator * cosTheta_i * cosTheta_o;
        SampledSpectrum ft = mDistribution.D( wm ) * mReflectance.T( R ) * mDistribution.G( wo, wi ) * abs( dot( wi, wm ) * dot( wo, wm ) / denominator );
        return mode == kTransportRadiance ? ft / ( etap * etap ) : ft;
    }

    BxDFSample Sample_f( float3 wo, float uc, float2 u, uint mode = kTransportRadiance, uint sampleFlags = kSampleAll ) {
        bool smooth = mEta == 1.0 || mDistribution.EffectivelySmooth();
        float3 wm = smooth ? float3( 0.0, 0.0, 1.0 ) : mDistribution.Sample_wm( wo, u );
        SampledSpectrum R = mReflectance.R( smooth ? CosTheta( wo ) : dot( wo, wm ), mEta );
        SampledSpectrum T = mReflectance.T( R );
        float pr = ( sampleFlags & kSampleReflection ) != 0 ? mReflectance.Average( R ) : 0.0;
        float pt = ( sampleFlags & kSampleTransmission ) != 0 ? mReflectance.Average( T ) : 0.0;

        if ( pr == 0.0 && pt == 0.0 ) {
            return InvalidBxDFSample();
        }

        if ( uc < pr / ( pr + pt ) ) {
            if ( smooth ) {
                float3 wi = float3( -wo.x, -wo.y, wo.z );
                return MakeBxDFSample( R / AbsCosTheta( wi ), wi, pr / ( pr + pt ), kBxDFReflection | kBxDFSpecular );
            }

            float3 wi = Reflect( wo, wm );

            if ( !SameHemisphere( wo, wi ) ) {
                return InvalidBxDFSample();
            }

            float pdf = mDistribution.PDF( wo, wm ) / ( 4.0 * abs( dot( wo, wm ) ) ) * pr / ( pr + pt );
            SampledSpectrum value = mDistribution.D( wm ) * mDistribution.G( wo, wi ) * R / ( 4.0 * CosTheta( wi ) * CosTheta( wo ) );
            return MakeBxDFSample( value, wi, pdf, kBxDFReflection | kBxDFGlossy );
        }

        float etap;
        float3 wi;

        if ( !Refract( wo, wm, mEta, etap, wi ) || ( !smooth && SameHemisphere( wo, wi ) ) || wi.z == 0.0 ) {
            return InvalidBxDFSample();
        }

        if ( smooth ) {
            SampledSpectrum ft = T / AbsCosTheta( wi ) / ( mode == kTransportRadiance ? etap * etap : 1.0 );
            return MakeBxDFSample( ft, wi, pt / ( pr + pt ), kBxDFTransmission | kBxDFSpecular, etap );
        }

        float denominator = dot( wi, wm ) + dot( wo, wm ) / etap;
        denominator *= denominator;
        float dwm_dwi = abs( dot( wi, wm ) ) / denominator;
        float pdf = mDistribution.PDF( wo, wm ) * dwm_dwi * pt / ( pr + pt );
        SampledSpectrum ft = T * mDistribution.D( wm ) * mDistribution.G( wo, wi ) * abs( dot( wi, wm ) * dot( wo, wm ) / ( CosTheta( wi ) * CosTheta( wo ) * denominator ) );
        return MakeBxDFSample( mode == kTransportRadiance ? ft / ( etap * etap ) : ft, wi, pdf, kBxDFTransmission | kBxDFGlossy, etap );
    }

    float PDF( float3 wo, float3 wi, uint mode = kTransportRadiance, uint sampleFlags = kSampleAll ) {
        if ( mEta == 1.0 || mDistribution.EffectivelySmooth() ) {
            return 0.0;
        }

        float3 wm;
        float etap;

        if ( !GeneralizedHalfVector( wo, wi, wm, etap ) ) {
            return 0.0;
        }

        SampledSpectrum R = mReflectance.R( dot( wo, wm ), mEta );
        float pr = ( sampleFlags & kSampleReflection ) != 0 ? mReflectance.Average( R ) : 0.0;
        float pt = ( sampleFlags & kSampleTransmission ) != 0 ? mReflectance.Average( mReflectance.T( R ) ) : 0.0;

        if ( pr == 0.0 && pt == 0.0 ) {
            return 0.0;
        }

        if ( CosTheta( wo ) * CosTheta( wi ) > 0.0 ) {
            return mDistribution.PDF( wo, wm ) / ( 4.0 * abs( dot( wo, wm ) ) ) * pr / ( pr + pt );
        }

        float denominator = dot( wi, wm ) + dot( wo, wm ) / etap;
        float dwm_dwi = abs( dot( wi, wm ) ) / ( denominator * denominator );
        return mDistribution.PDF( wo, wm ) * dwm_dwi * pt / ( pr + pt );
    }
};

// Keeps the slab sum finite as R approaches 1 ( the R = 1 case is excluded before dividing ).
static const float kMinThinSlabDenominator = 1e-6;

/** Thin dielectric slab ( 9.5.1 ): light reflects at the front or passes straight through after
 *  any number of internal bounces. With single-interface R and T = 1 - R, the slab's totals are
 *
 *    R' = R + T^2 R / ( 1 - R^2 ),   T' = 1 - R'
 *
 *  Both directions are specular: the mirror direction and -wo. */
struct ThinDielectricBxDF : IBxDF {
    float mEta;
    DielectricReflectance mReflectance;

    uint Flags() { return kBxDFReflection | kBxDFTransmission | kBxDFSpecular; }

    SampledSpectrum f( float3 wo, float3 wi, uint mode = kTransportRadiance ) { return SampledSpectrum( 0.0 ); }

    BxDFSample Sample_f( float3 wo, float uc, float2 u, uint mode = kTransportRadiance, uint sampleFlags = kSampleAll ) {
        // Per wavelength; the interface's own transmission weight applies to what leaves the slab.
        SampledSpectrum R = mReflectance.R( AbsCosTheta( wo ), mEta );
        SampledSpectrum interfaceT = 1.0 - R;
        R = select( R < 1.0, R + interfaceT * interfaceT * R / max( 1.0 - R * R, kMinThinSlabDenominator ), R );
        SampledSpectrum T = mReflectance.T( R );

        float pr = ( sampleFlags & kSampleReflection ) != 0 ? mReflectance.Average( R ) : 0.0;
        float pt = ( sampleFlags & kSampleTransmission ) != 0 ? mReflectance.Average( T ) : 0.0;

        if ( pr == 0.0 && pt == 0.0 ) {
            return InvalidBxDFSample();
        }

        if ( uc < pr / ( pr + pt ) ) {
            float3 wi = float3( -wo.x, -wo.y, wo.z );
            return MakeBxDFSample( R / AbsCosTheta( wi ), wi, pr / ( pr + pt ), kBxDFReflection | kBxDFSpecular );
        }

        float3 wi = -wo;
        return MakeBxDFSample( T / AbsCosTheta( wi ), wi, pt / ( pr + pt ), kBxDFTransmission | kBxDFSpecular );
    }

    float PDF( float3 wo, float3 wi, uint mode = kTransportRadiance, uint sampleFlags = kSampleAll ) { return 0.0; }
};

// FresnelMoment1( eta ) = integral_0^1 F( cos theta, eta ) cos theta d( cos theta ) * 2, fitted by
// PBRT ( 11.4.3 ) as a fifth-degree polynomial in eta.
static const uint kFresnelMoment1Terms = 6;
static const float kFresnelMoment1[kFresnelMoment1Terms] = { 0.45966, -1.73965, 3.37668, -3.904945, 2.49277, -0.68441 };

float FresnelMoment1( float eta ) {
    float result = 0.0;
    float power = 1.0;

    for ( uint i = 0; i < kFresnelMoment1Terms; ++i ) {
        result += kFresnelMoment1[i] * power;
        power *= eta;
    }

    return result;
}

/** Exit lobe of a subsurface path ( 11.4.3, NormalizedFresnelBxDF ): light that leaves the
 *  surface after scattering inside, distributed by the interface's transmission,
 *
 *    f( wo, wi ) = ( 1 - F( cos theta_i, eta ) ) / ( c pi ),   c = 1 - 2 FresnelMoment1( 1 / eta )
 *
 *  times eta^2 for radiance ( it was refracted into the denser side ). Sampled by the cosine. */
struct NormalizedFresnelBxDF : IBxDF {
    float mEta;

    uint Flags() { return kBxDFReflection | kBxDFDiffuse; }

    SampledSpectrum f( float3 wo, float3 wi, uint mode = kTransportRadiance ) {
        if ( !SameHemisphere( wo, wi ) ) {
            return SampledSpectrum( 0.0 );
        }

        float c = 1.0 - 2.0 * FresnelMoment1( 1.0 / mEta );
        float value = ( 1.0 - FrDielectric( CosTheta( wi ), mEta ) ) / ( c * kPi );
        return SampledSpectrum( mode == kTransportRadiance ? value * mEta * mEta : value );
    }

    BxDFSample Sample_f( float3 wo, float uc, float2 u, uint mode = kTransportRadiance, uint sampleFlags = kSampleAll ) {
        if ( ( sampleFlags & kSampleReflection ) == 0 ) {
            return InvalidBxDFSample();
        }

        float3 wi = SampleCosineHemisphere( u );
        wi.z = wo.z < 0.0 ? -wi.z : wi.z;
        return MakeBxDFSample( f( wo, wi, mode ), wi, CosineHemispherePDF( AbsCosTheta( wi ) ), kBxDFReflection | kBxDFDiffuse );
    }

    float PDF( float3 wo, float3 wi, uint mode = kTransportRadiance, uint sampleFlags = kSampleAll ) {
        if ( ( sampleFlags & kSampleReflection ) == 0 || !SameHemisphere( wo, wi ) ) {
            return 0.0;
        }

        return CosineHemispherePDF( AbsCosTheta( wi ) );
    }
};
