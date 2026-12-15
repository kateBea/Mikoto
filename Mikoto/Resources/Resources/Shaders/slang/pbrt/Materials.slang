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

// The path tracer's materials, built from PBRT's BxDFs ( chapters 9 and 14 ). A Surface ( the
// resolved glTF material at a hit ) becomes one MaterialBSDF in the local shading frame
// ( z = shading normal, facing the viewer ):
//
//   metallic-roughness   metallic * Conductor + ( 1 - metallic ) * dielectric base,
//                        under sheen and clear coat ( KHR_materials_sheen / _clearcoat layering )
//   conductor model      Conductor with the authored complex index, tinted by the base colour
//   dielectric           Dielectric ( thin-walled: ThinDielectric ), also a subsurface entry
//   subsurface exit      NormalizedFresnel
//
// The metal's complex index comes from its base colour ( Gulbrandsen 2014, below ). The
// dielectric base is a Trowbridge-Reitz dielectric interface with the material's F0 over a
// Lambertian with the base colour ( glTF's fresnel_mix, or PBRT's coated diffuse behind
// kPhysicalCoatedBase ). KHR_materials_specular and _iridescence colour the interfaces
// ( DielectricReflectance, ConductorBxDF::Fresnel ).
//
// The full BSDF is
//
//   f = Tc( wo ) Tc( wi ) [ s ( m f_metal + ( 1 - m ) f_base ) + f_sheen ] + f_coat
//
// with Tc( w ) = 1 - w_c F_c( cos theta ) the clear coat's transmission and s the sheen's albedo
// scaling of what lies below it. Sampling picks one of the five lobes by an estimate of its
// energy, samples it, and weights the result by that lobe's own f cos / ( p_lobe pdf ), which is
// unbiased whatever the choice probabilities. The mixture pdf, deterministic in ( wo, wi ), is
// reported for multiple importance sampling with light sampling.
//
// Colours become spectra at the path's wavelengths here ( SampledWavelengths, Spectrum.slang ):
// reflectances and F0s as albedo spectra, a conductor's authored complex index as unbounded ones.
// The Surface itself stays RGB.
//
// The denoiser separates lobes: kLobeDiffuse is the light that went through the base's interface
// to the diffuse; kLobeSpecular is everything reflected at an interface: the metal, the base's
// interface reflection, sheen and clear coat. Transmissive models ignore the split.

#pragma once

#include "Layered.slang"
#include "../base/PathTracing_Sampling.slang"
#include "../base/PathTracing_Types.slang"
#include "../base/SheenLayer_Helpers.slang"
#include "../base/Coat_Helpers.slang"

// The denoiser's lobe split ( matches DIFFUSE / SPECULAR in PathTracing_Constants ).
static const uint kLobeDiffuse = DIFFUSE;
static const uint kLobeSpecular = SPECULAR;

// Kinds of MaterialBSDF.
static const uint kMaterialBsdfNone = 0;
static const uint kMaterialBsdfOpaque = 1;
static const uint kMaterialBsdfConductor = 2;
static const uint kMaterialBsdfDielectric = 3;
static const uint kMaterialBsdfThinDielectric = 4;
static const uint kMaterialBsdfSubsurfaceExit = 5;

// Opaque lobes keep at least this GGX alpha ( twice PBRT's smooth threshold, Scattering.slang ),
// so they stay glossy: a specular lobe cannot reflect punctual lights, which are only reached by
// light sampling.
static const float kMinOpaqueAlpha = 2.0 * kSmoothAlpha;

// PBRT's coateddiffuse default slab thickness ( in units of the unit-extinction slab ).
static const float kCoatedBaseThickness = 0.01;

// KHR_materials_clearcoat: a fixed index of 1.5 ( F0 = 0.04 ).
static const float kClearCoatEta = 1.5;

// Gulbrandsen's mapping needs r < 1; a white metal is clamped just below.
static const float kMaxMetalReflectance = 0.9999;

// The dielectric index recovered from F0 stays finite.
static const float kMaxDielectricF0 = 0.999;

// Lobe choice: every lobe that can contribute keeps at least this probability.
static const float kMinLobeProbability = 0.05;

// Sheen half vectors: v.h below this cannot produce a usable reflection.
static const float kMinSheenHalfCosine = 1e-8;

// The opaque lobes, in sampling order.
static const uint kLobeIndexCoat = 0;
static const uint kLobeIndexSheen = 1;
static const uint kLobeIndexMetal = 2;
static const uint kLobeIndexReflection = 3; // the dielectric base's interface reflection
static const uint kLobeIndexDiffuse = 4;    // the diffuse base ( or the whole coated base )
static const uint kLobeIndexCount = 5;

/** The dielectric base follows glTF's fresnel_mix by default,
 *
 *    f_base = f_r( wo, wi ) + ( 1 - max R( wo . wh ) ) base / pi,
 *
 *  with f_r the interface's Trowbridge-Reitz reflection ( DielectricBxDF ): base colour stays the
 *  diffuse albedo, as glTF content is authored. PBRT's coated diffuse ( 14.3.2, LayeredBxDF ) is
 *  the physically layered alternative: light bounces between interface and diffuse, which
 *  darkens and saturates the base ( a 0.8 base reflects about 0.59 even under a smooth coat, and
 *  rough coats lose more ). It is kept behind this switch. */
static const bool kPhysicalCoatedBase = false;

/** Gulbrandsen, "Artist Friendly Metallic Fresnel", JCGT 3( 4 ), 2014: the complex index n + i k
 *  whose normal-incidence reflectance is r, with edge tint g:
 *
 *    n( r, g ) = g n_min( r ) + ( 1 - g ) n_max( r ),   n_min = ( 1 - r ) / ( 1 + r ),
 *                                                       n_max = ( 1 + sqrt( r ) ) / ( 1 - sqrt( r ) )
 *    k( r, n ) = sqrt( ( r ( n + 1 )^2 - ( n - 1 )^2 ) / ( 1 - r ) )
 *
 *  glTF's metal reflects white at grazing angles ( Schlick with F90 = 1 ), which is g = 1:
 *  n = n_min and k = 2 sqrt( r ) / ( 1 + r ). Then F( 0 ) = ( ( n - 1 )^2 + k^2 ) / ( ( n + 1 )^2 + k^2 ) = r. */
void GetMetalComplexIndex( SampledSpectrum reflectance, out SampledSpectrum eta, out SampledSpectrum k ) {
    SampledSpectrum r = clamp( reflectance, 0.0, kMaxMetalReflectance );
    eta = ( 1.0 - r ) / ( 1.0 + r );
    k = 2.0 * sqrt( r ) / ( 1.0 + r );
}

// Relative index of a dielectric with normal-incidence reflectance F0 = ( ( eta - 1 ) / ( eta + 1 ) )^2.
float GetDielectricEta( float f0 ) {
    float root = sqrt( clamp( f0, 0.0, kMaxDielectricF0 ) );
    return ( 1.0 + root ) / ( 1.0 - root );
}

TrowbridgeReitzDistribution MakeDistribution( float alpha ) {
    TrowbridgeReitzDistribution distribution;
    distribution.mAlphaX = alpha;
    distribution.mAlphaY = alpha;
    return distribution;
}

// OpenPBR's specular anisotropy a stretches the lobe along the shading frame's x, the surface
// tangent ( BSDF.slang's shading frame ), keeping alpha_x^2 + alpha_y^2 = 2 alpha^2:
//
//   alpha_x = alpha sqrt( 2 / ( 1 + ( 1 - a )^2 ) ),   alpha_y = ( 1 - a ) alpha_x
//
// A smooth interface ( alpha 0 ) stays specular; @p minimum keeps opaque lobes glossy.
TrowbridgeReitzDistribution MakeAnisotropicDistribution( float alpha, float anisotropy, float minimum = 0.0 ) {
    if ( !kPathAnisotropy || anisotropy <= 0.0 || alpha <= 0.0 ) {
        return MakeDistribution( alpha );
    }

    float along = alpha * sqrt( 2.0 / ( 1.0 + ( 1.0 - anisotropy ) * ( 1.0 - anisotropy ) ) );
    TrowbridgeReitzDistribution distribution;
    distribution.mAlphaX = max( along, minimum );
    distribution.mAlphaY = max( ( 1.0 - anisotropy ) * along, minimum );
    return distribution;
}

// glTF roughness is perceptual: alpha = roughness^2. Interfaces at or below the smooth roughness
// become specular; opaque lobes otherwise keep a glossy minimum.
float GetInterfaceAlpha( float roughness ) {
    return roughness <= kSmoothInterfaceRoughness ? 0.0 : max( roughness * roughness, kMinOpaqueAlpha );
}

// The surface's dielectric interface colouring: glTF specular ( or the specular-glossiness F0 ),
// iridescence and transmission.
DielectricReflectance GetSurfaceReflectance( Surface surface, SampledWavelengths lambda ) {
    DielectricReflectance reflectance = ExactDielectricReflectance( lambda );
    SampledSpectrum f0 = lambda.Albedo( surface.mDielectricF0 * surface.mSpecularStrength );
    reflectance.mHasSpecular = kPathSpecular && surface.mHasCustomSpecular;
    reflectance.mSpecularF0 = f0;
    reflectance.mSpecularF90 = surface.mSpecularStrength;
    reflectance.mFilm = kPathIridescence ? surface.mIridescence : float3( 0.0 );
    reflectance.mFilmF0 = f0;
    return reflectance;
}

/** One lobe's contribution: wi, its weight f cos / pdf ( already divided by the lobe's choice
 *  probability ), the mixture pdf for MIS, its BxDF flags and the index it crossed. */
struct MaterialSample {
    float3 mWi;
    SampledSpectrum mWeight;
    float mPdf;
    uint mFlags;
    float mEta;
};

MaterialSample InvalidMaterialSample() {
    MaterialSample sample = ( MaterialSample )0;
    sample.mEta = 1.0;
    return sample;
}

struct MaterialBSDF {
    uint mKind;

    ConductorBxDF mMetal;
    DielectricBxDF mInterface;    // the dielectric base's interface ( glTF: F0 0.04 unless specular says otherwise )
    DiffuseBxDF mDiffuse;
    CoatedDiffuseBxDF mCoated;    // kPhysicalCoatedBase only
    DielectricBxDF mDielectric;
    ThinDielectricBxDF mThinDielectric;
    NormalizedFresnelBxDF mExit;

    float mMetallic;
    SampledSpectrum mTint;          // conductor model: the base colour over the authored metal
    SampledSpectrum mBaseColor;
    float4 mAverageWeights;         // SampledWavelengths::AverageWeights

    // KHR_materials_sheen.
    SampledSpectrum mSheenColor;
    float mSheenRoughness;
    float mSheenAlbedo;
    float mSheenBaseScale;          // the albedo scaling below the sheen, from its RGB colour
    bool mUseSimplerSheen;

    // KHR_materials_clearcoat, with OpenPBR's coat index, tint and darkening ( Coat_Helpers.slang ).
    float mCoatWeight;
    TrowbridgeReitzDistribution mCoat;
    float mCoatEta;
    SampledSpectrum mCoatTint;      // lerp( 1, coat colour, w ): one everywhere without a coat
    float mCoatDarkening;
    float mCoatBaseAlbedo;
    float mCoatBaseRoughness;

    // What reaches the layers under the coat besides its transmission: its tint, then the
    // darkening by light it traps over the base ( view-dependent through K's smooth limit ).
    SampledSpectrum CoatSubstrate( float3 wo ) {
        if ( mCoatWeight <= 0.0 ) {
            return SampledSpectrum( 1.0 );
        }

        return mCoatTint * GetCoatDarkening( mCoatEta, mCoatDarkening, mCoatWeight, mCoatBaseAlbedo, mCoatBaseRoughness, AbsCosTheta( wo ) );
    }

    // Clear coat transmission Tc( w ) = 1 - w_c F_c( cos theta ).
    float CoatTransmission( float3 w ) {
        return mCoatWeight > 0.0 ? 1.0 - mCoatWeight * FrDielectric( AbsCosTheta( w ), mCoatEta ) : 1.0;
    }

    // Khronos albedo scaling below the sheen; the view-dependent albedo was looked up at the hit.
    float SheenBaseScale() {
        return mSheenBaseScale;
    }

    // The base interface's reflectance; one scalar 1 - max( R ) leaves the diffuse hue intact
    // under coloured reflection ( Khronos KHR_materials_specular / _iridescence ).
    SampledSpectrum InterfaceReflectance( float cosTheta ) {
        return mInterface.mReflectance.R( cosTheta, mInterface.mEta );
    }

    float DiffuseScale( float cosTheta ) {
        return 1.0 - saturate( MaxComponent( InterfaceReflectance( cosTheta ) ) );
    }

    uint CoatedLayers( uint lobes ) {
        return ( ( lobes & kLobeSpecular ) != 0 ? kLayerEntryReflection : 0u ) | ( ( lobes & kLobeDiffuse ) != 0 ? kLayerInterior : 0u );
    }

    /** Lobe choice probabilities from estimates of each lobe's energy towards wo; lobes outside
     *  `lobes` get none. */
    void LobeProbabilities( float3 wo, uint lobes, out float probability[kLobeIndexCount] ) {
        float energy[kLobeIndexCount];
        bool specular = ( lobes & kLobeSpecular ) != 0;
        bool diffuse = ( lobes & kLobeDiffuse ) != 0;
        float below = CoatTransmission( wo ) * SheenBaseScale();
        float entry = dot( InterfaceReflectance( AbsCosTheta( wo ) ), mAverageWeights );

        energy[kLobeIndexCoat] = specular && mCoatWeight > 0.0 ? mCoatWeight * FrDielectric( AbsCosTheta( wo ), mCoatEta ) : 0.0;
        energy[kLobeIndexSheen] = specular && any( mSheenColor > 0.0 ) ? MaxComponent( mSheenColor ) * mSheenAlbedo * GetSheenLobeScale( mSheenAlbedo, mUseSimplerSheen ) : 0.0;
        energy[kLobeIndexMetal] = specular && mMetallic > 0.0 ? below * mMetallic * max( MaxComponent( mBaseColor ), kMinLobeProbability ) : 0.0;

        if ( kPhysicalCoatedBase ) {
            // One lobe: the coated base, with whichever of its parts the lobes ask for.
            energy[kLobeIndexReflection] = 0.0;
            energy[kLobeIndexDiffuse] = mMetallic < 1.0 ? below * ( 1.0 - mMetallic ) * ( ( specular ? entry : 0.0 ) + ( diffuse ? ( 1.0 - entry ) * MaxComponent( mBaseColor ) : 0.0 ) ) : 0.0;
        }
        else {
            energy[kLobeIndexReflection] = specular && mMetallic < 1.0 ? below * ( 1.0 - mMetallic ) * entry : 0.0;
            energy[kLobeIndexDiffuse] = diffuse && mMetallic < 1.0 ? below * ( 1.0 - mMetallic ) * ( 1.0 - entry ) * MaxComponent( mBaseColor ) : 0.0;
        }

        float total = 0.0;

        for ( uint index = 0; index < kLobeIndexCount; ++index ) {
            total += energy[index];
        }

        float sum = 0.0;

        for ( uint index = 0; index < kLobeIndexCount; ++index ) {
            probability[index] = total > 0.0 && energy[index] > 0.0 ? max( energy[index] / total, kMinLobeProbability ) : 0.0;
            sum += probability[index];
        }

        for ( uint index = 0; index < kLobeIndexCount; ++index ) {
            probability[index] = sum > 0.0 ? probability[index] / sum : 0.0;
        }
    }

    // Sheen ( Charlie NDF, sampled by its projected density ): pdf = D( h ) n.h / ( 4 v.h ).
    SampledSpectrum SheenF( float3 wo, float3 wi ) {
        float3 wh = normalize( wo + wi );
        return mSheenColor * GetSheenBRDF( CosTheta( wo ), CosTheta( wi ), CosTheta( wh ), mSheenRoughness, mUseSimplerSheen ) *
               GetSheenLobeScale( mSheenAlbedo, mUseSimplerSheen );
    }

    float SheenPDF( float3 wo, float3 wi ) {
        float3 wh = normalize( wo + wi );
        return GetSheenDistribution( CosTheta( wh ), mSheenRoughness ) * CosTheta( wh ) / max( 4.0 * dot( wo, wh ), kMinSheenHalfCosine );
    }

    // Clear coat: a Trowbridge-Reitz reflection with the exact Fresnel of the coat's index ( 9.6 ),
    //   f = w_c D( wm ) G( wo, wi ) F_c( wo . wm ) / ( 4 cos theta_o cos theta_i ).
    SampledSpectrum CoatF( float3 wo, float3 wi ) {
        float3 wm = normalize( wo + wi );
        return SampledSpectrum( mCoatWeight * mCoat.D( wm ) * mCoat.G( wo, wi ) * FrDielectric( dot( wo, wm ), mCoatEta ) /
                       ( 4.0 * CosTheta( wo ) * CosTheta( wi ) ) );
    }

    float CoatPDF( float3 wo, float3 wi ) {
        float3 wm = normalize( wo + wi );
        return mCoat.PDF( wo, wm ) / ( 4.0 * abs( dot( wo, wm ) ) );
    }

    // The diffuse part of glTF's fresnel_mix: ( 1 - max R( wo . wh ) ) base / pi, wh = normalize( wo + wi ).
    SampledSpectrum DiffuseF( float3 wo, float3 wi ) {
        return DiffuseScale( dot( wo, normalize( wo + wi ) ) ) * mDiffuse.f( wo, wi );
    }

    // One lobe's f and pdf ( without its choice probability or the layers above it ).
    SampledSpectrum LobeF( uint index, float3 wo, float3 wi, uint lobes, out float pdf ) {
        switch ( index ) {
            case kLobeIndexCoat:
                pdf = CoatPDF( wo, wi );
                return CoatF( wo, wi );
            case kLobeIndexSheen:
                pdf = SheenPDF( wo, wi );
                return SheenF( wo, wi );
            case kLobeIndexMetal:
                pdf = mMetal.PDF( wo, wi );
                return mMetallic * mMetal.f( wo, wi );
            case kLobeIndexReflection:
                pdf = mInterface.PDF( wo, wi, kTransportRadiance, kSampleReflection );
                return ( 1.0 - mMetallic ) * mInterface.f( wo, wi );
            default:
                if ( kPhysicalCoatedBase ) {
                    pdf = mCoated.PDFLayers( wo, wi, kTransportRadiance, CoatedLayers( lobes ) );
                    return ( 1.0 - mMetallic ) * mCoated.EvaluateLayers( wo, wi, kTransportRadiance, CoatedLayers( lobes ) );
                }

                pdf = mDiffuse.PDF( wo, wi );
                return ( 1.0 - mMetallic ) * DiffuseF( wo, wi );
        }
    }

    // The layers a lobe lies under: the coat above everything but itself, the sheen's albedo
    // scaling above the metal and the base.
    SampledSpectrum LobeAttenuation( uint index, float3 wo, float3 wi ) {
        if ( index == kLobeIndexCoat ) {
            return SampledSpectrum( 1.0 );
        }

        SampledSpectrum coat = CoatTransmission( wo ) * CoatTransmission( wi ) * CoatSubstrate( wo );
        return index == kLobeIndexSheen ? coat : coat * SheenBaseScale();
    }

    /** f( wo, wi ) of the requested lobes and the matching mixture pdf. */
    SampledSpectrum Evaluate( float3 wo, float3 wi, uint lobes, out float pdf ) {
        pdf = 0.0;

        switch ( mKind ) {
            case kMaterialBsdfConductor: {
                if ( ( lobes & kLobeSpecular ) == 0 ) {
                    return SampledSpectrum( 0.0 );
                }

                pdf = mMetal.PDF( wo, wi );
                return mTint * mMetal.f( wo, wi );
            }
            // Kinds the specialized shader leaves out ( kPathFeatures ) fold to nothing.
            case kMaterialBsdfDielectric:
                if ( !kPathDielectric ) {
                    return SampledSpectrum( 0.0 );
                }

                pdf = mDielectric.PDF( wo, wi );
                return mDielectric.f( wo, wi );
            case kMaterialBsdfSubsurfaceExit:
                if ( !kPathSubsurface ) {
                    return SampledSpectrum( 0.0 );
                }

                pdf = mExit.PDF( wo, wi );
                return mExit.f( wo, wi );
            case kMaterialBsdfOpaque:
                break;
            default:
                return SampledSpectrum( 0.0 );
        }

        if ( !SameHemisphere( wo, wi ) || wo.z <= 0.0 ) {
            return SampledSpectrum( 0.0 );
        }

        float probability[kLobeIndexCount];
        LobeProbabilities( wo, lobes, probability );
        SampledSpectrum value = SampledSpectrum( 0.0 );

        for ( uint index = 0; index < kLobeIndexCount; ++index ) {
            if ( probability[index] > 0.0 ) {
                float lobePdf;
                value += LobeAttenuation( index, wo, wi ) * LobeF( index, wo, wi, lobes, lobePdf );
                pdf += probability[index] * lobePdf;
            }
        }

        return value;
    }

    // The mixture pdf of Evaluate without evaluating the stochastic layered f.
    float PDF( float3 wo, float3 wi, uint lobes ) {
        float pdf;

        if ( mKind != kMaterialBsdfOpaque || !kPhysicalCoatedBase ) {
            ( void )Evaluate( wo, wi, lobes, pdf );
            return pdf;
        }

        if ( !SameHemisphere( wo, wi ) || wo.z <= 0.0 ) {
            return 0.0;
        }

        float probability[kLobeIndexCount];
        LobeProbabilities( wo, lobes, probability );
        pdf = 0.0;
        pdf += probability[kLobeIndexCoat] > 0.0 ? probability[kLobeIndexCoat] * CoatPDF( wo, wi ) : 0.0;
        pdf += probability[kLobeIndexSheen] > 0.0 ? probability[kLobeIndexSheen] * SheenPDF( wo, wi ) : 0.0;
        pdf += probability[kLobeIndexMetal] > 0.0 ? probability[kLobeIndexMetal] * mMetal.PDF( wo, wi ) : 0.0;
        pdf += probability[kLobeIndexDiffuse] > 0.0 ?
            probability[kLobeIndexDiffuse] * mCoated.PDFLayers( wo, wi, kTransportRadiance, CoatedLayers( lobes ) ) : 0.0;
        return pdf;
    }

    // A BxDF sample as a MaterialSample with weight scale * f cos / pdf.
    MaterialSample FromBxDFSample( BxDFSample sample, SampledSpectrum scale ) {
        if ( sample.mPdf <= 0.0 || !any( sample.mF > 0.0 ) || sample.mWi.z == 0.0 ) {
            return InvalidMaterialSample();
        }

        MaterialSample result;
        result.mWi = sample.mWi;
        result.mWeight = scale * sample.mF * AbsCosTheta( sample.mWi ) / sample.mPdf;
        result.mPdf = sample.mPdf;
        result.mFlags = sample.mFlags;
        result.mEta = sample.mEta;
        return result;
    }

    // Samples one opaque lobe; the weight is that lobe's own f cos / pdf, without layers above it.
    MaterialSample SampleLobe( uint index, float3 wo, float uc, float2 u, uint lobes ) {
        switch ( index ) {
            case kLobeIndexMetal:
                return FromBxDFSample( mMetal.Sample_f( wo, uc, u ), SampledSpectrum( mMetallic ) );
            case kLobeIndexReflection:
                return FromBxDFSample( mInterface.Sample_f( wo, uc, u, kTransportRadiance, kSampleReflection ), SampledSpectrum( 1.0 - mMetallic ) );
            case kLobeIndexDiffuse: {
                if ( kPhysicalCoatedBase ) {
                    return FromBxDFSample( mCoated.SampleLayers( wo, uc, u, kTransportRadiance, CoatedLayers( lobes ) ), SampledSpectrum( 1.0 - mMetallic ) );
                }

                BxDFSample sample = mDiffuse.Sample_f( wo, uc, u );
                sample.mF = DiffuseF( wo, sample.mWi );
                return FromBxDFSample( sample, SampledSpectrum( 1.0 - mMetallic ) );
            }
            default:
                break;
        }

        // Coat and sheen sample a microfacet normal, then reflect about it.
        MaterialSample result = InvalidMaterialSample();
        bool coat = index == kLobeIndexCoat;
        float3 wm = coat ? mCoat.Sample_wm( wo, u ) : SampleSheenHalfVector( u, mSheenRoughness );

        if ( dot( wo, wm ) <= 0.0 ) {
            return result;
        }

        float3 wi = Reflect( wo, wm );
        float pdf = wi.z > 0.0 ? ( coat ? CoatPDF( wo, wi ) : SheenPDF( wo, wi ) ) : 0.0;

        if ( pdf > 0.0 ) {
            result.mWi = wi;
            result.mWeight = ( coat ? CoatF( wo, wi ) : SheenF( wo, wi ) ) * wi.z / pdf;
            result.mPdf = pdf;
            result.mFlags = kBxDFReflection | kBxDFGlossy;
        }

        return result;
    }

    /** Samples wi for wo with the requested lobes. `select` picks the lobe; uc and u drive it. */
    MaterialSample Sample( float3 wo, float select, float uc, float2 u, uint lobes ) {
        switch ( mKind ) {
            case kMaterialBsdfConductor:
                return ( lobes & kLobeSpecular ) != 0 ? FromBxDFSample( mMetal.Sample_f( wo, uc, u ), mTint ) : InvalidMaterialSample();
            // Kinds the specialized shader leaves out ( kPathFeatures ) fold to nothing.
            case kMaterialBsdfDielectric:
                if ( !kPathDielectric ) {
                    return InvalidMaterialSample();
                }

                return FromBxDFSample( mDielectric.Sample_f( wo, uc, u ), SampledSpectrum( 1.0 ) );
            case kMaterialBsdfThinDielectric:
                if ( !kPathDielectric ) {
                    return InvalidMaterialSample();
                }

                return FromBxDFSample( mThinDielectric.Sample_f( wo, uc, u ), SampledSpectrum( 1.0 ) );
            case kMaterialBsdfSubsurfaceExit:
                if ( !kPathSubsurface ) {
                    return InvalidMaterialSample();
                }

                return FromBxDFSample( mExit.Sample_f( wo, uc, u ), SampledSpectrum( 1.0 ) );
            case kMaterialBsdfOpaque:
                break;
            default:
                return InvalidMaterialSample();
        }

        if ( wo.z <= 0.0 ) {
            return InvalidMaterialSample();
        }

        float probability[kLobeIndexCount];
        LobeProbabilities( wo, lobes, probability );
        uint lobe = kLobeIndexCount;
        float cumulative = 0.0;

        for ( uint index = 0; index < kLobeIndexCount; ++index ) {
            cumulative += probability[index];

            if ( probability[index] > 0.0 && ( select < cumulative || index + 1 == kLobeIndexCount ) ) {
                lobe = index;
                break;
            }
        }

        // Floating-point sums can leave select just above the last cumulative value.
        for ( uint index = kLobeIndexCount; lobe == kLobeIndexCount && index > 0; --index ) {
            lobe = probability[index - 1] > 0.0 ? index - 1 : lobe;
        }

        if ( lobe == kLobeIndexCount ) {
            return InvalidMaterialSample();
        }

        MaterialSample result = SampleLobe( lobe, wo, uc, u, lobes );

        if ( result.mPdf <= 0.0 || !any( result.mWeight > 0.0 ) || result.mWi.z <= 0.0 ) {
            return InvalidMaterialSample();
        }

        result.mWeight *= LobeAttenuation( lobe, wo, result.mWi ) / probability[lobe];

        // Specular lobes report their choice probability; glossy ones the mixture density.
        result.mPdf = ( result.mFlags & kBxDFSpecular ) != 0 ? probability[lobe] : PDF( wo, result.mWi, lobes );
        return result.mPdf > 0.0 ? result : InvalidMaterialSample();
    }
};

MaterialBSDF MakeMaterialBSDF( Surface surface, SampledWavelengths lambda ) {
    MaterialBSDF bsdf = ( MaterialBSDF )0;
    bsdf.mBaseColor = lambda.Albedo( surface.mBase );
    bsdf.mAverageWeights = lambda.AverageWeights();
    bsdf.mSheenBaseScale = 1.0;
    bsdf.mCoatEta = kClearCoatEta;
    bsdf.mCoatTint = SampledSpectrum( 1.0 );

    if ( surface.mModel == MATERIAL_UNLIT ) {
        bsdf.mKind = kMaterialBsdfNone;
        return bsdf;
    }

    if ( kPathSubsurface && surface.mIsSubsurfaceExit ) {
        bsdf.mKind = kMaterialBsdfSubsurfaceExit;
        bsdf.mExit.mEta = surface.mIOR;
        return bsdf;
    }

    // The integrator has already made mIOR relative to the outside medium; the shading normal
    // faces the viewer, so the index is inverted when the ray arrives from inside.
    if ( kPathDielectric && ( surface.mModel == MATERIAL_DIELECTRIC || surface.mModel == MATERIAL_SUBSURFACE ) ) {
        DielectricReflectance reflectance = GetSurfaceReflectance( surface, lambda );
        reflectance.mTransmission = surface.mTransmission;

        if ( surface.mIsThinWalled ) {
            bsdf.mKind = kMaterialBsdfThinDielectric;
            bsdf.mThinDielectric.mEta = surface.mIOR;
            bsdf.mThinDielectric.mReflectance = reflectance;
            return bsdf;
        }

        bsdf.mKind = kMaterialBsdfDielectric;
        bsdf.mDielectric.mEta = surface.mIsFrontFace ? surface.mIOR : 1.0 / surface.mIOR;
        bsdf.mDielectric.mDistribution = MakeAnisotropicDistribution( surface.mRoughness <= kSmoothInterfaceRoughness ? 0.0 : surface.mRoughness * surface.mRoughness, surface.mSpecularAnisotropy );
        bsdf.mDielectric.mReflectance = reflectance;
        return bsdf;
    }

    if ( surface.mModel == MATERIAL_CONDUCTOR ) {
        bsdf.mKind = kMaterialBsdfConductor;
        bsdf.mMetal.mDistribution = MakeAnisotropicDistribution( GetInterfaceAlpha( surface.mRoughness ), surface.mSpecularAnisotropy, kMinOpaqueAlpha );
        bsdf.mMetal.mEta = lambda.Unbounded( surface.mAbsorption );
        bsdf.mMetal.mK = lambda.Unbounded( surface.mScattering );
        bsdf.mTint = bsdf.mBaseColor;
        return bsdf;
    }

    // glTF metallic-roughness ( and the specular-glossiness workflow, which arrives with its
    // specular colour as a custom interface F0 ).
    bsdf.mKind = kMaterialBsdfOpaque;
    bsdf.mMetallic = surface.mMetallic;
    float alpha = max( surface.mRoughness * surface.mRoughness, kMinOpaqueAlpha );

    bsdf.mMetal.mDistribution = MakeAnisotropicDistribution( alpha, surface.mSpecularAnisotropy, kMinOpaqueAlpha );
    GetMetalComplexIndex( bsdf.mBaseColor, bsdf.mMetal.mEta, bsdf.mMetal.mK );
    bsdf.mMetal.mFilm = kPathIridescence ? surface.mIridescence : float3( 0.0 );
    bsdf.mMetal.mFilmF0 = bsdf.mBaseColor;
    bsdf.mMetal.mLambda = lambda.IsSpectral() ? lambda.mLambda : float4( 0.0 );

    bsdf.mInterface.mDistribution = MakeAnisotropicDistribution( alpha, surface.mSpecularAnisotropy, kMinOpaqueAlpha );
    bsdf.mInterface.mEta = GetDielectricEta( AverageRgb( surface.mDielectricF0 ) );
    bsdf.mInterface.mReflectance = GetSurfaceReflectance( surface, lambda );
    bsdf.mDiffuse.mR = bsdf.mBaseColor;
    bsdf.mDiffuse.mRoughness = kPathDiffuseRoughness ? surface.mDiffuseRoughness : 0.0;

    if ( kPhysicalCoatedBase ) {
        bsdf.mCoated.mTop = bsdf.mInterface;
        bsdf.mCoated.mBottom = bsdf.mDiffuse;
        bsdf.mCoated.mThickness = kCoatedBaseThickness;
    }

    if ( kPathSheen ) {
        bsdf.mSheenColor = lambda.Albedo( surface.mSheenColor );
        bsdf.mSheenRoughness = surface.mSheenRoughness;
        bsdf.mSheenAlbedo = surface.mSheenAlbedo;
        bsdf.mUseSimplerSheen = surface.mUseSimplerVisibilityTerm;
        bsdf.mSheenBaseScale = any( surface.mSheenColor > 0.0 ) ? GetSheenBaseScale( surface.mSheenColor, surface.mSheenAlbedo, surface.mUseSimplerVisibilityTerm ) : 1.0;
    }

    if ( kPathClearCoat && surface.mModel == MATERIAL_CLEAR_COAT ) {
        bsdf.mCoatWeight = saturate( surface.mCoatWeight );
        bsdf.mCoat = MakeDistribution( max( surface.mCoatRoughness * surface.mCoatRoughness, kMinOpaqueAlpha ) );
        bsdf.mCoatEta = max( surface.mCoatIOR, 1.0 );
        bsdf.mCoatTint = lerp( SampledSpectrum( 1.0 ), lambda.Albedo( surface.mCoatColor ), bsdf.mCoatWeight );
        bsdf.mCoatDarkening = surface.mCoatDarkening;
        bsdf.mCoatBaseAlbedo = AverageRgb( surface.mBase );
        bsdf.mCoatBaseRoughness = lerp( 1.0, surface.mRoughness, surface.mMetallic );
    }

    return bsdf;
}
