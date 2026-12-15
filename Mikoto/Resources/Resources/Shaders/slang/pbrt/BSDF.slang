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

// The path tracer's BSDF interface ( PBRT v4's BSDF class, 9.1.2 ): a material's BxDFs in the
// shading frame of a hit, called with world-space directions. view and light both point away
// from the surface. Media scatter with the Henyey-Greenstein phase function instead ( 11.3.1 ).
//
// The shading frame has z along the shading normal, which faces the viewer. PBRT trusts the
// shading frame alone; here a pair whose geometric side disagrees with its shading side is
// rejected, so normal maps cannot leak light through a surface:
//
//   reflection     ( n_s . l > 0 ):  n_g . v > 0 and n_g . l > 0
//   transmission   ( n_s . l < 0 ):  n_g . v > 0 and n_g . l < 0
//
// SampleBSDF returns f and pdf such that f |n_s . l| / pdf is the sample's weight. For lobe
// mixtures the pdf is the mixture density used for MIS ( see pbrt/Materials.slang ). Values are
// spectra at the path's wavelengths lambda.

#pragma once

#include "Materials.slang"
#include "Hair.slang"

// HenyeyGreensteinPhaseFunction and SampleHenyeyGreenstein come from base/PathTracing_Media.slang.

// Grazing samples: the cosine a weight is divided by when converted back into f.
static const float kMinReportedCosine = 1e-8;

// Hair scatters all around the fibre, through it as well as off it, so its directions are not
// tested against the strip's sides. Its frame: x along the fibre, z the shading normal.
HairBSDF MakeSurfaceHairBSDF( Surface surface, SampledWavelengths lambda ) {
    return MakeHairBSDF( surface.mHair.x, surface.mIOR, lambda.Unbounded( surface.mAbsorption ), surface.mHair.y, surface.mHair.z, surface.mHair.w );
}

float3 ToHairLocal( Surface surface, float3 direction ) {
    float3 y = cross( surface.mNormal, surface.mTangent );
    return float3( dot( direction, surface.mTangent ), dot( direction, y ), dot( direction, surface.mNormal ) );
}

float3 ToHairWorld( Surface surface, float3 local ) {
    float3 y = cross( surface.mNormal, surface.mTangent );
    return surface.mTangent * local.x + y * local.y + surface.mNormal * local.z;
}

bool IsGeometrySideConsistent( Surface surface, float3 view, float3 light ) {
    if ( dot( surface.mNormal, view ) <= 0.0 || dot( surface.mGeometricNormal, view ) <= 0.0 ) {
        return false;
    }

    bool reflection = dot( surface.mNormal, light ) > 0.0;
    return ( dot( surface.mGeometricNormal, light ) > 0.0 ) == reflection;
}

// The shading frame: z along the shading normal, and x along the surface's anisotropic tangent
// when its lobe stretches ( MakeAnisotropicDistribution ); any frame otherwise.
float3 ToShadingLocal( Surface surface, float3 v ) {
    if ( kPathAnisotropy && surface.mSpecularAnisotropy > 0.0 ) {
        float3 bitangent = cross( surface.mNormal, surface.mTangent );
        return float3( dot( v, surface.mTangent ), dot( v, bitangent ), dot( v, surface.mNormal ) );
    }

    return ToLocal( v, surface.mNormal );
}

float3 ToShadingWorld( Surface surface, float3 v ) {
    if ( kPathAnisotropy && surface.mSpecularAnisotropy > 0.0 ) {
        return surface.mTangent * v.x + cross( surface.mNormal, surface.mTangent ) * v.y + surface.mNormal * v.z;
    }

    return ToWorld( v, surface.mNormal );
}

/** f( view, light ) of the requested lobes and the mixture pdf of sampling light from view. */
SampledSpectrum EvaluateBSDF( Surface surface, float3 view, float3 light, SampledWavelengths lambda, out float pdf, uint lobes = ALL_LOBES ) {
    pdf = 0.0;

    if ( surface.mModel == MATERIAL_MEDIUM ) {
        pdf = HenyeyGreensteinPhaseFunction( dot( view, light ), surface.mAnisotropy );
        return SampledSpectrum( pdf );
    }

    // Hair's lobes are all glossy: they belong to the specular signal.
    if ( kPathHair && surface.mModel == MATERIAL_HAIR ) {
        if ( ( lobes & SPECULAR ) == 0 ) {
            return SampledSpectrum( 0.0 );
        }

        HairBSDF hair = MakeSurfaceHairBSDF( surface, lambda );
        float3 wo = ToHairLocal( surface, view );
        float3 wi = ToHairLocal( surface, light );
        pdf = hair.Pdf( wo, wi, lambda );
        return hair.F( wo, wi );
    }

    if ( !IsGeometrySideConsistent( surface, view, light ) ) {
        return SampledSpectrum( 0.0 );
    }

    MaterialBSDF bsdf = MakeMaterialBSDF( surface, lambda );
    return bsdf.Evaluate( ToShadingLocal( surface, view ), ToShadingLocal( surface, light ), lobes, pdf );
}

/** Samples a direction from the requested lobes. Delta lobes report their choice probability as
 *  the pdf and set mIsDelta. */
BSDFSample SampleBSDF( Surface surface, float3 view, inout PathSampler random, SampledWavelengths lambda, uint lobes = ALL_LOBES ) {
    BSDFSample result = ( BSDFSample )0;
    result.mEta = 1.0;

    if ( surface.mModel == MATERIAL_MEDIUM ) {
        result.mDirection = SampleHenyeyGreenstein( view, surface.mAnisotropy, random.Get2D() );
        result.mPDF = HenyeyGreensteinPhaseFunction( dot( view, result.mDirection ), surface.mAnisotropy );
        result.mValue = SampledSpectrum( result.mPDF );
        return result;
    }

    // A fixed number of dimensions per scattering event keeps the sampler's dimensions aligned.
    float select = random.Get1D();
    float uc = random.Get1D();
    float2 u = random.Get2D();

    // Hair: f and pdf of the sampled direction, as PBRT's HairBxDF::Sample_f returns them.
    if ( kPathHair && surface.mModel == MATERIAL_HAIR ) {
        if ( ( lobes & SPECULAR ) == 0 ) {
            return result;
        }

        HairBSDF hair = MakeSurfaceHairBSDF( surface, lambda );
        float3 wo = ToHairLocal( surface, view );
        float3 wi = hair.Sample( wo, select, u, lambda );
        float pdf = hair.Pdf( wo, wi, lambda );

        if ( pdf <= 0.0 ) {
            return result;
        }

        result.mDirection = ToHairWorld( surface, wi );
        result.mPDF = pdf;
        result.mValue = hair.F( wo, wi );
        return result;
    }

    if ( dot( surface.mNormal, view ) <= 0.0 || dot( surface.mGeometricNormal, view ) <= 0.0 ) {
        return result;
    }

    MaterialBSDF bsdf = MakeMaterialBSDF( surface, lambda );
    MaterialSample sample = bsdf.Sample( ToShadingLocal( surface, view ), select, uc, u, lobes );

    if ( sample.mPdf <= 0.0 || !any( sample.mWeight > 0.0 ) ) {
        return result;
    }

    float3 direction = ToShadingWorld( surface, sample.mWi );

    if ( !IsGeometrySideConsistent( surface, view, direction ) ) {
        return result;
    }

    // Callers weight by f |cos| / pdf; express the sample's weight that way.
    result.mDirection = direction;
    result.mPDF = sample.mPdf;
    result.mValue = sample.mWeight * sample.mPdf / max( AbsCosTheta( sample.mWi ), kMinReportedCosine );
    result.mIsDelta = ( sample.mFlags & kBxDFSpecular ) != 0;
    result.mIsTransmitted = ( sample.mFlags & kBxDFTransmission ) != 0;
    result.mEta = result.mIsTransmitted ? sample.mEta : 1.0;
    return result;
}

/** Denoiser guides for the clear coat ( 13e.8 ): the coat covers the base with Tc( n . v ) and adds
 *  its own reflection w_c F_c( n . v ) to the specular albedo, as MaterialBSDF layers it. */
void ApplyCoatToGuides( Surface surface, float cosView, inout float3 diffuse, inout float3 specular ) {
    if ( surface.mModel != MATERIAL_CLEAR_COAT || surface.mCoatWeight <= 0.0 ) {
        return;
    }

    float coat = surface.mCoatWeight * FrDielectric( saturate( cosView ), max( surface.mCoatIOR, 1.0 ) );
    diffuse *= 1.0 - coat;
    specular = saturate( specular * ( 1.0 - coat ) + coat );
}

// Transmissive models send all their light to the specular signal ( SpecularProbability ).
bool IsTransmissiveGuide( Surface surface ) {
    return surface.mModel == MATERIAL_DIELECTRIC || surface.mModel == MATERIAL_SUBSURFACE;
}

/** The share of the requested lobes that is specular, for splitting denoiser signals: one minus
 *  the coated base's interior share of the reflected energy. Only opaque materials have a
 *  diffuse part. */
float SpecularProbability( Surface surface, float3 view, uint lobes ) {
    if ( ( lobes & SPECULAR ) == 0 ) {
        return 0.0;
    }

    if ( ( lobes & DIFFUSE ) == 0 || surface.mModel == MATERIAL_HAIR ) {
        return 1.0;
    }

    // Guides are RGB.
    MaterialBSDF bsdf = MakeMaterialBSDF( surface, RgbWavelengths() );

    if ( bsdf.mKind != kMaterialBsdfOpaque ) {
        return 1.0;
    }

    // Estimates of the reflected energy towards view, as for the lobe choice.
    float3 wo = ToLocal( view, surface.mNormal );
    float entry = AverageRgb( bsdf.InterfaceReflectance( AbsCosTheta( wo ) ).xyz );
    float interior = ( 1.0 - bsdf.mMetallic ) * ( 1.0 - entry ) * MaxComponent( surface.mBase ) *
                     bsdf.CoatTransmission( wo ) * bsdf.SheenBaseScale();
    float reflected = bsdf.mMetallic * MaxComponent( surface.mBase ) + ( 1.0 - bsdf.mMetallic ) * entry;
    reflected = reflected * bsdf.CoatTransmission( wo ) * bsdf.SheenBaseScale() +
                bsdf.mCoatWeight * FrDielectric( AbsCosTheta( wo ), bsdf.mCoatEta ) +
                MaxComponent( bsdf.mSheenColor ) * bsdf.mSheenAlbedo * GetSheenLobeScale( bsdf.mSheenAlbedo, bsdf.mUseSimplerSheen );

    if ( interior <= 0.0 ) {
        return 1.0;
    }

    return clamp( reflected / ( reflected + interior ), kMinLobeProbability, 1.0 - kMinLobeProbability );
}
