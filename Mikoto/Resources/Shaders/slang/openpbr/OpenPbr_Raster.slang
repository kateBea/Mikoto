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


// OpenPBR for raster: the path tracer's surface BxDF ( OpenPbr_Surface ), evaluated in RGB lanes, for
// each light, so direct lighting matches the reference exactly; and image lighting by the same
// lobes' directional albedos, from the energy tables where they exist:
//
//   L_env = S [ b_d E_c( mu_o ) / pi * E_diffuse + s_c E_d( mu_o ) L_spec + m ( F_ss E_ss L_spec + F_ms E_ms E_diffuse ) ]
//           + c R_c( mu_o ) L_coat + w_f R_f( mu_o ) fuzz_color E_diffuse
//
// S is the BxDF's view-side cover ( coat absorption, reflectance and darkening, then fuzz ), E_c the
// opaque-dielectric table's energy complement ( what the interface lets through to the body ), E_d
// = 1 - E_c the interface's directional albedo, R_c the coat's and R_f the fuzz's. The metal follows
// Fdez-Agüera's multiple-scattering split sum: F_ss E_ss = F0 A + t B from the BRDF LUT's scale and
// bias ( t the edge tint, approximating F82 at grazing ), E_ms the metal table's energy complement,
// F_avg = F0 + ( 1 - F0 ) / 21 and F_ms = F_ss E_ss F_avg / ( 1 - E_ms F_avg ).
// Fdez-Agüera, "A Multiple-Scattering Microfacet Model for Real-Time Image-Based Lighting", JCGT 8( 1 ), 2019.

#pragma once

#include "OpenPbr_Parameters.slang"
#include "OpenPbr_Surface.slang"

// Hemispherical average of Schlick's Fresnel: F0 + ( 1 - F0 ) / 21.
static const float kSchlickAverageWeight = 1.0 / 21.0;

// Floors against division at grazing views and degenerate frames.
static const float kOpenPbrRasterMinCosine = 1e-4;

// OpenPBR's thin_film_thickness is in micrometres; the Airy reflectance takes nanometres.
static const float kOpenPbrMicrometresToNanometres = 1000.0;
static const float kOpenPbrRasterMinLength2 = 1e-12;

/** OpenPBR's inputs in RGB lanes. Raster draws a solid object's interior from outside only, so the
 *  transmission colour tints at the interface, and a solid object's subsurface is diffuse light of
 *  subsurface_color that the screen-space pass blurs ( SubsurfaceLighting ). */
OpenPbrSurfaceInputs MakeOpenPbrRasterInputs( OpenPbrPoint p ) {
    OpenPbrSurfaceInputs inputs;
    float bodySubsurface = p.mThinWalled ? 0.0 : saturate( p.mSubsurfaceWeight );
    inputs.mBaseWeight = p.mBaseWeight;
    inputs.mBaseColor = RgbLanes( lerp( p.mBaseColor, p.mSubsurfaceColor, bodySubsurface ) );
    inputs.mDiffuseRoughness = p.mDiffuseRoughness;
    inputs.mMetalness = p.mMetalness;
    inputs.mSpecularWeight = p.mSpecularWeight;
    inputs.mSpecularColor = RgbLanes( p.mSpecularColor );
    inputs.mSpecularRoughness = p.mSpecularRoughness;
    inputs.mSpecularAnisotropy = p.mSpecularAnisotropy;
    inputs.mSpecularIor = p.mSpecularIor;
    inputs.mTransmissionWeight = p.mTransmissionWeight;
    inputs.mTransmissionTint = RgbLanes( p.mTransmissionColor );
    inputs.mThinWalled = p.mThinWalled;
    inputs.mSubsurfaceWeight = p.mThinWalled ? p.mSubsurfaceWeight : 0.0;
    inputs.mSubsurfaceColor = RgbLanes( p.mSubsurfaceColor );
    inputs.mCoatWeight = p.mCoatWeight;
    inputs.mCoatColor = RgbLanes( p.mCoatColor );
    inputs.mCoatRoughness = p.mCoatRoughness;
    inputs.mCoatAnisotropy = p.mCoatAnisotropy;
    inputs.mCoatIor = p.mCoatIor;
    inputs.mCoatDarkening = p.mCoatDarkening;
    inputs.mCoatNormal = float3( 0.0 );
    inputs.mCoatRotation = p.mCoatRotation - p.mSpecularRotation;
    inputs.mIrisWeight = p.mIrisWeight;
    inputs.mFuzzWeight = p.mFuzzWeight;
    inputs.mFuzzColor = RgbLanes( p.mFuzzColor );
    inputs.mFuzzRoughness = p.mFuzzRoughness;
    inputs.mThinFilmWeight = p.mThinFilmWeight;
    inputs.mThinFilmThickness = p.mThinFilmThickness;
    inputs.mThinFilmIor = p.mThinFilmIor;
    inputs.mLambda = float4( 0.0 );
    inputs.mExteriorIor = 1.0;
    return inputs;
}

/** A shaded point: the BxDF in its frame ( z the shading normal, x the anisotropy tangent ). */
struct OpenPbrRasterSurface {
    OpenPbrSurfaceBxDF mBxDF;
    OpenPbrPoint mPoint;
    float3 mNormal;
    float3 mTangent;
    float3 mBitangent;
    float3 mWo;// the view in the frame

    float3 ToLocal( float3 w ) {
        return float3( dot( w, mTangent ), dot( w, mBitangent ), dot( w, mNormal ) );
    }

    /** f( v, l ) |n . l| of the lobes asked for ( OpenPbrLobe* ). */
    float3 EvaluateLight( OpenPbrTableBindings tables, float3 l, uint lobes = OpenPbrLobesAll ) {
        float3 wi = ToLocal( l );
        if ( wi.z == 0.0 ) {
            return float3( 0.0 );
        }
        OpenPbrSurfaceBxDF bxdf = mBxDF;
        bxdf.mLobes = lobes;
        return bxdf.f( tables, mWo, wi ).rgb * abs( wi.z );
    }
};

/** tangent: any direction across the normal ( the specular's anisotropy direction ); anisotropic lobes
 *  stretch along it. coatNormal: geometry_coat_normal in world space, or zero for the shading normal. */
OpenPbrRasterSurface MakeOpenPbrRasterSurface( OpenPbrTableBindings tables, OpenPbrPoint p, float3 normal, float3 tangent, float3 view,
                                               float3 coatNormal = float3( 0.0 ) ) {
    OpenPbrRasterSurface surface;
    surface.mPoint = p;
    surface.mNormal = normal;
    float3 across = tangent - normal * dot( normal, tangent );
    if ( dot( across, across ) <= kOpenPbrRasterMinLength2 ) {
        across = abs( normal.z ) < 0.999 ? cross( float3( 0.0, 0.0, 1.0 ), normal ) : float3( 1.0, 0.0, 0.0 );
    }
    surface.mTangent = normalize( across );
    surface.mBitangent = cross( normal, surface.mTangent );
    surface.mWo = surface.ToLocal( view );
    surface.mWo.z = max( surface.mWo.z, kOpenPbrRasterMinCosine );
    surface.mWo = normalize( surface.mWo );
    OpenPbrSurfaceInputs inputs = MakeOpenPbrRasterInputs( p );
    inputs.mCoatNormal = surface.ToLocal( coatNormal );
    surface.mBxDF = MakeOpenPbrSurface( tables, surface.mWo, inputs );
    return surface;
}

/** Image lighting's weights: what multiplies the irradiance ( mDiffuse ), the environment prefiltered
 *  at the specular roughness ( mSpecular ) and at the coat's ( mCoat ), and the refracted environment
 *  ( mTransmission, along mRefraction ). */
struct OpenPbrEnvironmentWeights {
    float3 mDiffuse;
    float3 mSpecular;
    float3 mCoat;
    float3 mTransmission;
    float3 mRefraction;
};

/** The thin film's tint on image lighting. The split sum's Fresnel at the view angle becomes the
 *  film's Airy reflectance over the same substrate ( EvaluateThinFilmFresnel ), so the specular weight
 *  scales by
 *
 *    lerp( 1, R_film( mu ) / F_Schlick( mu ), thin_film_weight ),   F_Schlick( mu ) = F0 + ( 1 - F0 )( 1 - mu )^5
 *
 *  as Filament's iridescence replaces its IBL Fresnel. The lights get the exact film from the BxDF. */
float3 GetOpenPbrThinFilmEnvironmentScale( OpenPbrPoint p, float3 f0, float mu ) {
    if ( p.mThinFilmWeight <= 0.0 || p.mThinFilmThickness <= 0.0 ) {
        return float3( 1.0 );
    }

    float3 plain = f0 + ( 1.0 - f0 ) * pow( 1.0 - mu, 5.0 );
    float3 film = EvaluateThinFilmFresnel( 1.0, p.mThinFilmIor, mu, p.mThinFilmThickness * kOpenPbrMicrometresToNanometres, f0 );
    return lerp( float3( 1.0 ), film / max( plain, kOpenPbrRasterMinCosine ), saturate( p.mThinFilmWeight ) );
}

/** brdf: the BRDF LUT's scale and bias ( A, B ) at the view's cosine and the specular roughness. */
OpenPbrEnvironmentWeights GetOpenPbrEnvironmentWeights( OpenPbrRasterSurface surface, OpenPbrTableBindings tables, float2 brdf, float3 view ) {
    OpenPbrPoint p = surface.mPoint;
    OpenPbrSurfaceBxDF bxdf = surface.mBxDF;
    float mu = surface.mWo.z;
    OpenPbrEnvironmentWeights weights = ( OpenPbrEnvironmentWeights )0;

    // The base under the coat and fuzz: the view side's cover, and the coat's absorption.
    float3 cover = bxdf.mViewScale.rgb * ( 1.0 - bxdf.mFuzz.Reflected() ) * bxdf.CoatPassage( mu ).rgb;
    float dielectric = 1.0 - p.mMetalness;
    float translucent = bxdf.mTranslucentWeight;

    // The dielectric interface and the body it lets light into.
    float complement = OpenPbrOpaqueDielectricEnergyComplement( tables, bxdf.mDielectric.mEta, bxdf.mDielectric.mTableAlpha, mu );
    float3 body = bxdf.mDielectric.mAlbedo.rgb * complement * ( 1.0 - bxdf.mDielectric.mDiffuseTransmission );
    weights.mDiffuse = cover * dielectric * ( 1.0 - translucent ) * body * lerp( 1.0, kIrisMeanLight, p.mIrisWeight );
    float dielectricRatio = ( p.mSpecularIor - 1.0 ) / ( p.mSpecularIor + 1.0 );
    float3 dielectricF0 = float3( dielectricRatio * dielectricRatio );
    weights.mSpecular = cover * dielectric * p.mSpecularColor * ( 1.0 - complement ) * GetOpenPbrThinFilmEnvironmentScale( p, dielectricF0, mu );

    // Transmission: the interface's complement, tinted, along the refracted view ( unbent through a
    // thin wall ).
    if ( p.mTransmissionWeight > 0.0 ) {
        weights.mTransmission = cover * dielectric * p.mTransmissionWeight * complement * p.mTransmissionColor;
        float3 refracted = refract( -view, surface.mNormal, 1.0 / max( p.mSpecularIor, 1.0 ) );
        weights.mRefraction = p.mThinWalled || dot( refracted, refracted ) <= kOpenPbrRasterMinLength2 ? -view : refracted;
    }

    // The metal: Fdez-Agüera's single and multiple scattering.
    if ( p.mMetalness > 0.0 ) {
        float3 f0 = p.mBaseColor * p.mBaseWeight;
        float3 single = ( f0 * brdf.x + p.mSpecularColor * brdf.y ) * GetOpenPbrThinFilmEnvironmentScale( p, f0, mu );
        float lost = bxdf.mMetal.mEnergyComplementOut;
        float3 average = f0 + ( 1.0 - f0 ) * kSchlickAverageWeight;
        float3 multiple = single * average / max( 1.0 - lost * average, kOpenPbrRasterMinCosine );
        weights.mSpecular += cover * p.mMetalness * single;
        weights.mDiffuse += cover * p.mMetalness * multiple * lost;
    }

    // The coat's and the fuzz's own reflections.
    if ( bxdf.mCoatWeight > 0.0 ) {
        weights.mCoat = float3( bxdf.mCoatWeight * bxdf.mCoat.Reflectance( tables, mu ) );
    }
    weights.mDiffuse += bxdf.mFuzz.mColor.rgb * bxdf.mFuzz.Reflected();
    return weights;
}

/** The split sum's scale and bias ( A, B ) without a LUT: Karis's fit for mobile ( "Physically Based
 *  Shading on Mobile", 2014 ), for passes that have no BRDF LUT bound ( thumbnails ). */
/** The emission the viewer sees: the record's radiance under the coat and fuzz ( GetOpenPbrEmissionCover ). */
float3 GetOpenPbrViewedEmission( OpenPbrTableBindings tables, OpenPbrPoint p, float NdotV ) {
    return p.mEmission * GetOpenPbrEmissionCover( tables, NdotV, p.mCoatWeight, p.mCoatColor, p.mCoatRoughness, p.mCoatIor,
                                                  p.mFuzzWeight, p.mFuzzRoughness );
}

float2 GetEnvironmentBrdfApproximation( float roughness, float NdotV ) {
    const float4 c0 = float4( -1.0, -0.0275, -0.572, 0.022 );
    const float4 c1 = float4( 1.0, 0.0425, 1.04, -0.04 );
    float4 r = roughness * c0 + c1;
    float a004 = min( r.x * r.x, exp2( -9.28 * NdotV ) ) * r.x + r.y;
    return float2( -1.04, 1.04 ) * a004 + r.zw;
}
