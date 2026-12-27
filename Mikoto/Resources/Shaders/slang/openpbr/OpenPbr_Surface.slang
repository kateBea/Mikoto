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

// The OpenPBR surface for the path tracer: the base ( metal and dielectric mixed by metalness )
// under a coat under fuzz, following Adobe's openpbr-bsdf for each piece. Directions are in the
// local shading frame ( z along the normal ), f excludes the cosine, as pbrt's BxDFs.
//
//   f = f_fuzz + ( 1 - z E_fuzz( mu_o ) ) [ c f_coat + S( wo ) S'( wi ) [ m f_metal + ( 1 - m ) f_dielectric ] ]
//   f_dielectric = ( 1 - t ) [ ( 1 - s ) f_glossy_diffuse + s f_subsurface ] + t f_translucent
//
// t is transmission_weight, s subsurface_weight. Subsurface is the translucent interface untinted:
// what it transmits enters the volume, where the path tracer's BSSRDF walk takes over
// ( mSubsurfaceShare ). Thin-walled, subsurface is the glossy-diffuse body's diffuse transmission
// instead. A ray inside the object ( wo below the surface ) meets only the translucent interface:
// coat and fuzz lie outside, as Adobe's library treats them.
//
// c is coat_weight. The base only sees what the coat lets through: on the view side
// S( wo ) = T( wo ) ( 1 - c E_coat( mu_o ) ) Delta, the coat's reflectance taken out, its absorption
// T and the darkening Delta of light trapped by internal reflection; on the light side only the
// absorption S'( wi ) = T( wi ). Fuzz ( weight z ) covers everything the same way: what it doesn't
// reflect from the view reaches the coated surface. Leaving out each layer's light-side reflection
// keeps a white surface at exactly one seen from any fixed view, as Adobe's default does
// ( OPENPBR_RECIPROCAL_COAT_AND_FUZZ 0 ).

#include "OpenPbr_Translucent.slang"

// Lobe groups f can be restricted to, as the path tracer's denoisers split signals: the
// glossy-diffuse body's diffuse part, and everything else. The values match its DIFFUSE and SPECULAR.
static const uint OpenPbrLobeDiffuse = 1u;
static const uint OpenPbrLobeSpecular = 2u;
static const uint OpenPbrLobesAll = OpenPbrLobeDiffuse | OpenPbrLobeSpecular;

// The share of a thin-walled subsurface's diffuse light sent through the slab: OpenPBR's thin-walled
// subsurface scatters as much to the back as to the front.
static const float kOpenPbrThinDiffuseTransmission = 0.5;

// The OpenPBR inputs the surface takes, colours already in the path's lanes ( RGB or wavelengths ).
struct OpenPbrSurfaceInputs {
    float mBaseWeight;
    SampledSpectrum mBaseColor;
    float mDiffuseRoughness;
    float mMetalness;

    float mSpecularWeight;
    SampledSpectrum mSpecularColor;
    float mSpecularRoughness;
    float mSpecularAnisotropy;
    float mSpecularIor;

    float mTransmissionWeight;
    SampledSpectrum mTransmissionTint;// transmission_color at depth zero; white when a volume absorbs instead
    bool mThinWalled;                 // geometry_thin_walled: transmission crosses a slab without bending

    float mSubsurfaceWeight;
    SampledSpectrum mSubsurfaceColor;// thin-walled only: the diffuse transmission's colour

    float mCoatWeight;
    SampledSpectrum mCoatColor;
    float mCoatRoughness;
    float mCoatAnisotropy;
    float mCoatIor;
    float mCoatDarkening;
    float3 mCoatNormal;// geometry_coat_normal in the BxDF's frame; zero for the shading normal
    float mCoatRotation;// the coat anisotropy's turn from the specular's, in turns

    float mIrisWeight;// how much of the base is an iris, facing along z, with the coat's normal as its cornea's

    float mFuzzWeight;
    SampledSpectrum mFuzzColor;
    float mFuzzRoughness;

    float mThinFilmWeight;
    float mThinFilmThickness;// micrometres, as OpenPBR's thin_film_thickness
    float mThinFilmIor;
    float4 mLambda;          // the path's wavelengths, or zero when rendering RGB

    float mExteriorIor;// the medium the ray arrives from, 1 for air
};

/** Fuzz: Zeltner, Burley and Chiang's volumetric sheen fitted by a linearly transformed cosine
 *  ( SIGGRAPH 2022 ). In the frame turned so wo lies in the xz plane, the cosine distribution
 *  D_o( w ) = max( 0, z ) / pi is stretched by M = [ a 0 b; 0 a 0; 0 0 1 ]^-1 ( the table holds the
 *  inverse's a and b, and the lobe's albedo R ):
 *
 *    D( wi ) = D_o( M^-1 wi / |M^-1 wi| ) |det M^-1| / |M^-1 wi|^3 = z a² / ( pi |M^-1 wi|^4 )
 *
 *  f( wo, wi ) mu_i = z R color D( wi ), and sampling draws a cosine direction and applies M.
 *  https://github.com/tizian/ltc-sheen */
struct OpenPbrFuzz {
    float3 mCoefficients;// a^-1, b^-1 and R at the view, from the fuzz LTC table
    float mWeight;
    SampledSpectrum mColor;
    float2 mViewAzimuth;// cos and sin of wo's azimuth: the LTC frame is turned by it

    // Into the frame with wo in the xz plane ( turn by -phi_o ), and back.
    float3 ToStandard( float3 w ) {
        return float3( mViewAzimuth.x * w.x + mViewAzimuth.y * w.y, mViewAzimuth.x * w.y - mViewAzimuth.y * w.x, w.z );
    }

    float3 FromStandard( float3 w ) {
        return float3( mViewAzimuth.x * w.x - mViewAzimuth.y * w.y, mViewAzimuth.x * w.y + mViewAzimuth.y * w.x, w.z );
    }

    float Distribution( float3 w ) {
        float aInverse = mCoefficients.x;
        float bInverse = mCoefficients.y;
        float3 original = float3( aInverse * w.x + bInverse * w.z, aInverse * w.y, w.z );
        float length2 = dot( original, original );
        if ( length2 == 0.0 || aInverse == 0.0 || w.z <= 0.0 ) {
            return 0.0;
        }
        float scale = aInverse / length2;
        return kInvPi * w.z * scale * scale;
    }

    float Reflected() {
        return mWeight * mCoefficients.z;
    }

    SampledSpectrum f( float3 wo, float3 wi ) {
        if ( mWeight <= 0.0 || wo.z <= 0.0 || wi.z <= 0.0 ) {
            return SampledSpectrum( 0.0 );
        }
        return mColor * ( Reflected() * Distribution( ToStandard( wi ) ) / wi.z );
    }

    float PDF( float3 wo, float3 wi ) {
        return mWeight <= 0.0 || wo.z <= 0.0 || wi.z <= 0.0 ? 0.0 : Distribution( ToStandard( wi ) );
    }

    float3 Sample( float2 u ) {
        float radius = sqrt( u.x );
        float phi = kTwoPi * u.y;
        float3 original = float3( radius * cos( phi ), radius * sin( phi ), sqrt( max( 0.0, 1.0 - u.x ) ) );
        float a = 1.0 / mCoefficients.x;
        float3 w = float3( original.x * a - original.z * mCoefficients.y * a, original.y * a, original.z );
        return FromStandard( normalize( w ) );
    }
};

// Hemispherical average of dielectric Fresnel for a relative index, as a fit ( Adobe's
// openpbr_average_fresnel, after d'Eon and Irving 2011 ): the coat's K terms use it.
float OpenPbrAverageFresnel( float eta ) {
    if ( eta > 1.0 ) {
        return ( eta - 1.0 ) / ( 4.08567 + 1.00071 * eta );
    }
    return 0.997118 + 0.1014 * eta - 0.965241 * eta * eta - 0.130607 * eta * eta * eta;
}

/** The coat's reflection: a GGX dielectric interface of the coat's index ( separable G ). Its
 *  directional reflectance is 1 - the opaque-dielectric table's complement. */
struct OpenPbrCoatReflection {
    TrowbridgeReitzDistribution mDistribution;
    float mEta;
    float mTableAlpha;

    float Reflectance( OpenPbrTableBindings tables, float cosTheta ) {
        return 1.0 - OpenPbrOpaqueDielectricEnergyComplement( tables, mEta, mTableAlpha, cosTheta );
    }

    float f( float3 wo, float3 wi ) {
        if ( !SameHemisphere( wo, wi ) || wo.z <= 0.0 ) {
            return 0.0;
        }
        float3 wm = wi + wo;
        if ( dot( wm, wm ) == 0.0 ) {
            return 0.0;
        }
        wm = normalize( wm );
        return mDistribution.D( wm ) * FrDielectric( abs( dot( wo, wm ) ), mEta ) * OpenPbrSmithG2( mDistribution, wo, wi ) / ( 4.0 * wi.z * wo.z );
    }

    float PDF( float3 wo, float3 wi ) {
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
};

// Bounds the path length through the coat at a million thicknesses ( Adobe's guard ): at grazing
// angles the refracted cosine reaches zero and pow( 1, inf ) is NaN on some GPUs.
static const float OpenPbrMinimumRefractedCosine2 = 1e-12;

/** The share of emission leaving the stack toward a direction cosTheta from the normal. Emission sits
 *  under the coat and fuzz ( OpenPBR ): it crosses the coat once, absorbed along the refracted path by
 *  sqrt( coat_color ) per unit thickness ( the coat's one-way transmittance ), then only what the coat's
 *  interface lets out, 1 - c R_coat( mu ), and under the fuzz 1 - w R_fuzz( mu ):
 *
 *    cover( mu ) = lerp( 1, sqrt( coat_color )^( 1 / mu_t ), c ) ( 1 - c R_coat( mu ) ) ( 1 - w R_fuzz( mu ) )
 *
 *  mu_t is the cosine inside the coat. The coat's darkening is left out: it describes base light the coat
 *  returns to the base. The surface BxDF's Emitted() uses the same view-side terms with the darkening.
 *  Every renderer evaluates it toward its viewer, the path tracer's light sampling included, so light
 *  sampling and emitter hits agree. */
float3 GetOpenPbrEmissionCover( OpenPbrTableBindings tables, float cosTheta, float coatWeight, float3 coatColor, float coatRoughness,
    float coatIor, float fuzzWeight, float fuzzRoughness ) {
    float mu = saturate( cosTheta );
    float3 cover = float3( 1.0 );
    float c = saturate( coatWeight );
    if ( c > 0.0 && mu > 0.0 ) {
        float eta = max( coatIor, 1.0 );
        float refracted2 = max( OpenPbrMinimumRefractedCosine2, 1.0 - ( 1.0 - mu * mu ) / ( eta * eta ) );
        float3 along = pow( sqrt( max( coatColor, float3( 0.0 ) ) ), float3( 1.0 / sqrt( refracted2 ) ) );
        float alpha = max( coatRoughness * coatRoughness, OpenPbrMinimumAlpha );
        float reflectance = 1.0 - OpenPbrOpaqueDielectricEnergyComplement( tables, eta, alpha, mu );
        cover = lerp( float3( 1.0 ), along, c ) * ( 1.0 - c * reflectance );
    }
    float w = saturate( fuzzWeight );
    if ( w > 0.0 ) {
        cover *= 1.0 - w * OpenPbrFuzzLtc( tables, mu, saturate( fuzzRoughness ) ).z;
    }
    return cover;
}

// An iris under its cornea, which gathers light like a lens: the iris is brighter than its angle to the light says,
// and brightest on the side away from it. Fitted to rays traced through a cornea of human size ( radius 7.8 mm, index
// 1.336, the iris 2.95 mm below its top and 5.8 mm wide ), as light on the iris over light on a surface that faces it:
//
//   E( p, l ) = ( 0.305 + 0.945 c - 0.115 p.l - 0.515 c |p|^2 ) * smoothstep( where the last ray lands )
//
// p goes across the iris, 1 at its rim; l is the direction to the light and c its cosine. RMS error 0.07; the plain
// cosine's is 0.22.
static const float kIrisRimSine = 0.5;// how far the eyeball's normal has turned at the rim: 5.9 mm on a ball of 12 mm
static const float4 kIrisLight = float4( 0.305, 0.945, -0.115, -0.515 );
static const float4 kIrisLitEdge = float4( 0.672, 0.493, -0.67, 0.404 );
static const float kIrisHorizon = 0.1;
static const float kIrisMeanLight = 1.17;// from everywhere at once

float GetIrisLight( float3 corneaNormal, float3 toLight ) {
    float2 place = corneaNormal.xy / kIrisRimSine;
    float cosine = toLight.z;
    float sideways = length( toLight.xy );
    float2 direction = sideways > 0.0 ? toLight.xy / sideways : float2( 1.0, 0.0 );
    float along = dot( place, direction );
    float across = dot( place, float2( -direction.y, direction.x ) );

    float light = kIrisLight.x + kIrisLight.y * cosine + kIrisLight.z * along * sideways + kIrisLight.w * cosine * dot( place, place );
    float lit = smoothstep( 0.0, kIrisLitEdge.w, along + kIrisLitEdge.x + kIrisLitEdge.y * cosine + kIrisLitEdge.z * across * across );
    return max( light, 0.0 ) * lit * smoothstep( 0.0, kIrisHorizon, cosine );
}

struct OpenPbrSurfaceBxDF {
    OpenPbrMetalBxDF mMetal;
    OpenPbrOpaqueDielectricBxDF mDielectric;
    OpenPbrTranslucentBxDF mTranslucent;
    OpenPbrThinWalledBxDF mSlab;
    bool mThinWalled;
    // The translucent interface's weight in the dielectric, t + ( 1 - t ) s for a solid object ( its
    // tint mixes transmission_color and the untinted subsurface entry ), t when thin-walled.
    float mTranslucentWeight;
    SampledSpectrum mSubsurfaceShare;// of a transmission through the interface, the part entering subsurface
    uint mLobes;                     // OpenPbrLobe* f is restricted to
    OpenPbrCoatReflection mCoat;
    OpenPbrFuzz mFuzz;

    float mMetalness;
    float mIrisWeight;
    uint mMode;// kTransportRadiance or kTransportImportance, for refraction
    float mCoatWeight;
    SampledSpectrum mCoatTransmission;// sqrt( coat_color ): transmittance through the coat at normal incidence
    SampledSpectrum mViewScale;       // S( wo )

    // The coat's own frame in the BxDF's ( geometry_coat_normal, and its anisotropy's turn ): the coat's
    // lobe and its passage are evaluated there, the base and fuzz in the shading frame.
    float3 mCoatTangent;
    float3 mCoatBitangent;
    float3 mCoatNormal;

    float3 ToCoat( float3 w ) {
        return float3( dot( w, mCoatTangent ), dot( w, mCoatBitangent ), dot( w, mCoatNormal ) );
    }

    float3 FromCoat( float3 w ) {
        return mCoatTangent * w.x + mCoatBitangent * w.y + mCoatNormal * w.z;
    }

    // Lobe choice: fuzz, then coat, then metal or dielectric.
    float mFuzzProbability;
    float mCoatProbability;
    float mMetalProbability;

    // T( w ): the coat's absorption along the refracted path, mixed by coverage.
    SampledSpectrum CoatPassage( float cosTheta ) {
        if ( mCoatWeight <= 0.0 || cosTheta <= 0.0 ) {
            return SampledSpectrum( 1.0 );
        }
        float sin2 = 1.0 - cosTheta * cosTheta;
        float refracted = sqrt( max( OpenPbrMinimumRefractedCosine2, 1.0 - sin2 / ( mCoat.mEta * mCoat.mEta ) ) );
        SampledSpectrum along = pow( max( mCoatTransmission, SampledSpectrum( 0.0 ) ), SampledSpectrum( 1.0 / refracted ) );
        return lerp( SampledSpectrum( 1.0 ), along, mCoatWeight );
    }

    SampledSpectrum Base( OpenPbrTableBindings tables, float3 wo, float3 wi ) {
        SampledSpectrum value = SampledSpectrum( 0.0 );
        bool specular = ( mLobes & OpenPbrLobeSpecular ) != 0;
        if ( mMetalness > 0.0 && specular ) {
            value += mMetalness * mMetal.f( tables, wo, wi );
        }
        if ( mMetalness < 1.0 && mTranslucentWeight < 1.0 ) {
            SampledSpectrum body = SampledSpectrum( 0.0 );
            if ( ( mLobes & OpenPbrLobeSpecular ) != 0 ) {
                body += mDielectric.Specular( wo, wi );
            }
            if ( ( mLobes & OpenPbrLobeDiffuse ) != 0 ) {
                // f times the cosine is what counts, so the iris's light stands in for the cosine.
                float gathered = mIrisWeight > 0.0 && wi.z > 0.0 ? GetIrisLight( mCoatNormal, wi ) / wi.z : 1.0;
                body += mDielectric.Diffuse( tables, wo, wi ) * lerp( 1.0, gathered, mIrisWeight );
            }
            value += ( 1.0 - mMetalness ) * ( 1.0 - mTranslucentWeight ) * body;
        }
        if ( mMetalness < 1.0 && mTranslucentWeight > 0.0 && specular ) {
            value += ( 1.0 - mMetalness ) * mTranslucentWeight * ( mThinWalled ? mSlab.f( tables, wo, wi ) : mTranslucent.f( tables, wo, wi, mMode ) );
        }
        return value;
    }

    /** Light the surface emits toward wo: emission sits under the coat and fuzz, so it reaches the
     *  viewer through the same view-side attenuation the base sees ( the coat's absorption, its
     *  reflectance, the darkening, then the fuzz ). luminance is emission_luminance in shader
     *  units ( nits times kPhotometricScale ), color emission_color. */
    SampledSpectrum Emitted( SampledSpectrum color, float luminance ) {
        return color * luminance * mViewScale * ( 1.0 - mFuzz.Reflected() );
    }

    SampledSpectrum f( OpenPbrTableBindings tables, float3 wo, float3 wi ) {
        float3 coatWi = ToCoat( wi );
        SampledSpectrum value = Base( tables, wo, wi ) * mViewScale * CoatPassage( coatWi.z );
        bool specular = ( mLobes & OpenPbrLobeSpecular ) != 0;
        if ( mCoatWeight > 0.0 && specular && wi.z > 0.0 ) {
            // A coat normal tilts the coat's lobe: its cosine is the coat's own, so the shading-normal
            // correction |wi . n_c| / |wi . n| keeps f cos integrating to the coat's albedo ( Veach 5.3 ).
            value += mCoatWeight * mCoat.f( ToCoat( wo ), coatWi ) * ( max( coatWi.z, 0.0 ) / wi.z );
        }
        return ( specular ? mFuzz.f( wo, wi ) : SampledSpectrum( 0.0 ) ) + value * ( 1.0 - mFuzz.Reflected() );
    }

    float PDF( float3 wo, float3 wi ) {
        float under = 1.0 - mFuzzProbability;
        float baseProbability = under * ( 1.0 - mCoatProbability );
        float pdf = mFuzzProbability * mFuzz.PDF( wo, wi ) + under * mCoatProbability * mCoat.PDF( ToCoat( wo ), ToCoat( wi ) );
        pdf += baseProbability * mMetalProbability * mMetal.PDF( wo, wi );
        float dielectric = baseProbability * ( 1.0 - mMetalProbability );
        pdf += dielectric * ( 1.0 - mTranslucentWeight ) * mDielectric.PDF( wo, wi );
        pdf += dielectric * mTranslucentWeight * ( mThinWalled ? mSlab.PDF( wo, wi ) : mTranslucent.PDF( wo, wi ) );
        return pdf;
    }

    BxDFSample Sample_f( OpenPbrTableBindings tables, float3 wo, float uc, float2 u ) {
        if ( wo.z == 0.0 || ( wo.z < 0.0 && mTranslucentWeight <= 0.0 ) ) {
            return InvalidBxDFSample();
        }

        // One uniform number picks the lobe and is stretched back to [0, 1) for the lobe's own choice.
        float3 wi;
        if ( uc < mFuzzProbability ) {
            wi = mFuzz.Sample( u );
        }
        else if ( ( uc = ( uc - mFuzzProbability ) / max( 1.0 - mFuzzProbability, 1e-6 ) ) < mCoatProbability ) {
            float3 coatWo = ToCoat( wo );
            if ( coatWo.z <= 0.0 ) {
                return InvalidBxDFSample();
            }
            wi = FromCoat( Reflect( coatWo, mCoat.mDistribution.Sample_wm( coatWo, u ) ) );
        }
        else {
            float rest = ( uc - mCoatProbability ) / max( 1.0 - mCoatProbability, 1e-6 );
            if ( rest < mMetalProbability ) {
                wi = mMetal.Sample_f( tables, wo, rest / max( mMetalProbability, 1e-6 ), u ).mWi;
            }
            else {
                float choice = ( rest - mMetalProbability ) / max( 1.0 - mMetalProbability, 1e-6 );
                if ( choice < mTranslucentWeight ) {
                    float remapped = choice / max( mTranslucentWeight, 1e-6 );
                    BxDFSample glass = mThinWalled ? mSlab.Sample_f( tables, wo, remapped, u ) : mTranslucent.Sample_f( tables, wo, remapped, u, mMode );
                    if ( glass.mPdf <= 0.0 ) {
                        return InvalidBxDFSample();
                    }
                    wi = glass.mWi;
                }
                else {
                    BxDFSample body = mDielectric.Sample_f( tables, wo, ( choice - mTranslucentWeight ) / max( 1.0 - mTranslucentWeight, 1e-6 ), u );
                    if ( body.mPdf <= 0.0 ) {
                        return InvalidBxDFSample();
                    }
                    wi = body.mWi;
                }
            }
        }

        float pdf = PDF( wo, wi );
        if ( pdf <= 0.0 || wi.z == 0.0 ) {
            return InvalidBxDFSample();
        }
        bool transmitted = wi.z * wo.z < 0.0;
        return MakeBxDFSample( f( tables, wo, wi ), wi, pdf, ( transmitted ? kBxDFTransmission : kBxDFReflection ) | kBxDFGlossy,
                               transmitted && !mThinWalled && mTranslucentWeight > 0.0 ? mTranslucent.SideEta( wo.z ) : 1.0 );
    }
};

OpenPbrSurfaceBxDF MakeOpenPbrSurface( OpenPbrTableBindings tables, float3 wo, OpenPbrSurfaceInputs inputs, uint mode = kTransportRadiance,
                                       uint lobes = OpenPbrLobesAll ) {
    OpenPbrSurfaceBxDF surface;
    surface.mMode = mode;
    surface.mLobes = lobes;

    // A solid object's subsurface enters through the translucent interface without its tint; the
    // interface's tint mixes the two by weight, and SubsurfaceShare tells them apart again.
    float t = saturate( inputs.mTransmissionWeight );
    float s = saturate( inputs.mSubsurfaceWeight ) * ( 1.0 - t );
    float entry = inputs.mThinWalled ? 0.0 : s;
    surface.mTranslucentWeight = t + entry;
    SampledSpectrum tint = t * inputs.mTransmissionTint + SampledSpectrum( entry );
    SampledSpectrum translucentTint = surface.mTranslucentWeight > 0.0 ? tint / surface.mTranslucentWeight : SampledSpectrum( 1.0 );
    surface.mSubsurfaceShare = entry > 0.0 ? SampledSpectrum( entry ) / max( tint, SampledSpectrum( 1e-6 ) ) : SampledSpectrum( 0.0 );

    // From inside only the translucent interface remains ( the coat and fuzz are on the outside ).
    // A thin wall has no inside: both faces are outer faces. The caller face-forwards the shading
    // frame for thin-walled hits, so wo arrives above the surface and the coat and fuzz apply.
    bool inside = wo.z < 0.0;
    if ( inside ) {
        inputs.mCoatWeight = 0.0;
        inputs.mFuzzWeight = 0.0;
    }
    float c = saturate( inputs.mCoatWeight );
    surface.mCoatWeight = c;

    // The coat's frame: its normal ( the shading normal unless a coat normal is given ), and the
    // specular tangent turned by the coat's rotation, made perpendicular to it.
    float3 coatNormal = dot( inputs.mCoatNormal, inputs.mCoatNormal ) > 0.0 ? normalize( inputs.mCoatNormal ) : float3( 0.0, 0.0, 1.0 );
    float turn = kTwoPi * inputs.mCoatRotation;
    float3 coatTangent = float3( cos( turn ), sin( turn ), 0.0 );
    coatTangent -= coatNormal * dot( coatNormal, coatTangent );
    surface.mCoatNormal = coatNormal;
    surface.mCoatTangent = dot( coatTangent, coatTangent ) > 0.0 ? normalize( coatTangent ) : float3( 1.0, 0.0, 0.0 );
    surface.mCoatBitangent = cross( surface.mCoatNormal, surface.mCoatTangent );
    float coatViewCosine = saturate( surface.ToCoat( wo ).z );
    surface.mMetalness = saturate( inputs.mMetalness );
    surface.mIrisWeight = saturate( inputs.mIrisWeight );
    SampledSpectrum baseColor = inputs.mBaseColor * inputs.mBaseWeight;

    // Indices: the coat is entered from the exterior; under it, the base's index is relative to the
    // coat ( blended in by coverage ), after specular_weight modulates it against that medium.
    float coatIor = lerp( inputs.mExteriorIor, inputs.mCoatIor, c );
    float baseIor = coatIor * OpenPbrApplySpecularWeightToIor( inputs.mSpecularIor / coatIor, inputs.mSpecularWeight );
    // A base of lower index than the coat ( glass under lacquer ) would see total internal reflection
    // the real layered interface doesn't: Adobe's library reflects at the inverted ratio instead.
    float baseEta = coatIor > baseIor && baseIor >= inputs.mExteriorIor ? coatIor / baseIor : baseIor / coatIor;

    // A rough coat also blurs what lies beneath it, more as its index bends light more ( Adobe's
    // refinement of the specification's heuristic ): roughness combines in fourth powers.
    float coatEta = inputs.mCoatIor / inputs.mExteriorIor;
    float bend = 1.0 - ( coatEta >= 1.0 ? 1.0 / coatEta : coatEta );
    float r = inputs.mSpecularRoughness;
    float rc = inputs.mCoatRoughness;
    float baseRoughness = lerp( r, pow( min( 1.0, r * r * r * r + bend * rc * rc * rc * rc ), 0.25 ), c );

    surface.mMetal = MakeOpenPbrMetal( tables, wo, baseRoughness, inputs.mSpecularAnisotropy, baseColor, inputs.mSpecularColor );
    // Thin-walled subsurface turns the body's diffuse part toward subsurface_color and sends half of
    // it through; the body's weight is what transmission leaves.
    float thinSubsurface = inputs.mThinWalled && t < 1.0 ? s / ( 1.0 - t ) : 0.0;
    SampledSpectrum bodyColor = lerp( baseColor, inputs.mSubsurfaceColor, thinSubsurface );
    surface.mDielectric = MakeOpenPbrOpaqueDielectric( tables, wo, baseRoughness, inputs.mSpecularAnisotropy, baseEta, 1.0,
                                                       inputs.mSpecularColor, bodyColor, inputs.mDiffuseRoughness );
    surface.mDielectric.mDiffuseTransmission = kOpenPbrThinDiffuseTransmission * thinSubsurface;

    // The thin film sits on the base's interface: metal, glossy-diffuse and translucent alike.
    float3 film = float3( saturate( inputs.mThinFilmWeight ), inputs.mThinFilmIor, inputs.mThinFilmThickness * 1000.0 );
    surface.mMetal.mFilm = film;
    surface.mMetal.mLambda = inputs.mLambda;
    surface.mDielectric.mFilm = film;
    surface.mDielectric.mLambda = inputs.mLambda;

    // Refraction uses the true ratio: unlike opaque reflection, light really enters the lower index.
    surface.mTranslucent = MakeOpenPbrTranslucent( tables, wo, baseRoughness, inputs.mSpecularAnisotropy, baseIor / coatIor,
                                                   inputs.mSpecularColor, translucentTint );
    surface.mTranslucent.mFilm = film;
    surface.mTranslucent.mLambda = inputs.mLambda;
    surface.mThinWalled = inputs.mThinWalled;
    surface.mSlab = MakeOpenPbrThinWalled( tables, wo, baseRoughness, inputs.mSpecularAnisotropy, baseIor / coatIor,
                                          inputs.mSpecularColor, inputs.mTransmissionTint );

    float2 coatAlpha = OpenPbrAnisotropicAlpha( rc, inputs.mCoatAnisotropy );
    surface.mCoat.mDistribution.mAlphaX = coatAlpha.x;
    surface.mCoat.mDistribution.mAlphaY = coatAlpha.y;
    surface.mCoat.mEta = coatEta;
    surface.mCoat.mTableAlpha = max( rc * rc, OpenPbrMinimumAlpha );
    surface.mCoatTransmission = sqrt( max( inputs.mCoatColor, SampledSpectrum( 0.0 ) ) );

    // Darkening ( OpenPBR 1.1.1's interfaced-Lambertian model ): light the base reflects back into
    // the coat is partly reflected down again by the coat's underside, K of it on average, and each
    // return meets the base's albedo E_b: Delta = ( 1 - K ) / ( 1 - K E_b ). K is the smooth-base
    // average Fresnel K_s for a smooth base and K_r = 1 - ( 1 - <F> ) / eta² for a rough one, blended
    // by the base's effective roughness.
    float averageFresnel = OpenPbrAverageFresnel( coatEta );
    float kSmooth = averageFresnel;
    float kRough = 1.0 - ( 1.0 - averageFresnel ) / ( coatEta * coatEta );
    float dielectricSpecularity = OpenPbrAverageFresnel( baseEta );
    float specularity = ( 1.0 - surface.mMetalness ) * dielectricSpecularity + surface.mMetalness;
    float k = lerp( kSmooth, kRough, lerp( 1.0, baseRoughness, specularity ) );
    SampledSpectrum metalAlbedo = OpenPbrF82TintAverage( baseColor, inputs.mSpecularColor ) * surface.mMetalness;
    SampledSpectrum dielectricAlbedo = ( 1.0 - surface.mMetalness ) * lerp( baseColor, SampledSpectrum( 1.0 ), dielectricSpecularity );
    SampledSpectrum baseAlbedo = metalAlbedo + dielectricAlbedo;
    SampledSpectrum delta = ( 1.0 - k ) / max( 1.0 - k * baseAlbedo, SampledSpectrum( 1e-6 ) );
    SampledSpectrum darkening = lerp( SampledSpectrum( 1.0 ), delta, c * saturate( inputs.mCoatDarkening ) );

    float coatReflectance = c > 0.0 ? c * surface.mCoat.Reflectance( tables, coatViewCosine ) : 0.0;
    surface.mViewScale = surface.CoatPassage( coatViewCosine ) * ( 1.0 - coatReflectance ) * darkening;

    // Lobe choice by estimated albedo, as each lobe's builder estimates its own.
    float metal = surface.mMetalness * MaxComponent( OpenPbrF82TintAverage( baseColor, inputs.mSpecularColor ) );
    float glossyDiffuse = max( MaxComponent( baseColor ), MaxComponent( inputs.mSpecularColor ) * 0.1 );
    float dielectric = ( 1.0 - surface.mMetalness ) * lerp( glossyDiffuse, MaxComponent( translucentTint ), surface.mTranslucentWeight );
    surface.mMetalProbability = metal + dielectric > 0.0 ? metal / ( metal + dielectric ) : 0.0;
    float base = ( metal + dielectric ) * MaxComponent( surface.mViewScale );
    surface.mCoatProbability = coatReflectance + base > 0.0 ? coatReflectance / ( coatReflectance + base ) : 0.0;

    surface.mFuzz.mWeight = saturate( inputs.mFuzzWeight );
    surface.mFuzz.mColor = inputs.mFuzzColor;
    surface.mFuzz.mCoefficients = surface.mFuzz.mWeight > 0.0 ? OpenPbrFuzzLtc( tables, saturate( wo.z ), saturate( inputs.mFuzzRoughness ) ) : float3( 1.0, 0.0, 0.0 );
    float azimuth = length( wo.xy );
    surface.mFuzz.mViewAzimuth = azimuth > 0.0 ? wo.xy / azimuth : float2( 1.0, 0.0 );
    float fuzz = surface.mFuzz.Reflected() * MaxComponent( inputs.mFuzzColor );
    float under = ( coatReflectance + base ) * ( 1.0 - surface.mFuzz.Reflected() );
    surface.mFuzzProbability = fuzz + under > 0.0 ? fuzz / ( fuzz + under ) : 0.0;
    return surface;
}
