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

// Surface scattering for the path tracer: a diffuse + GGX specular mixture with
// optional sheen and iridescence, plus the Henyey-Greenstein phase function for
// media. Evaluation and sampling use the same lobe mixture, so the BSDF pdf and
// the light-sampling pdf are comparable in solid angle (required by MIS).
//
// Ref: https://pbr-book.org/4ed/Reflection_Models/Roughness_Using_Microfacet_Theory
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/util/scattering.h

#pragma once

#include "Iridescence_Helpers.slang"
#include "SheenLayer_Helpers.slang"

// Trowbridge-Reitz (GGX) normal distribution, alpha = roughness^2:
//
//                       alpha^2
//   D( h ) = ---------------------------------------
//            pi ( sin^2 theta_h + cos^2 theta_h alpha^2 )^2
float TrowbridgeReitzGGXDistribution( float cosine, float alpha ) {
    float cosine2 = cosine * cosine;
    float denominator = max( 1.0 - cosine2, 0.0 ) + cosine2 * alpha * alpha;
    return alpha * alpha / ( PI * denominator * denominator );
}

// Smith auxiliary function for GGX:
//   Lambda( w ) = ( sqrt( 1 + alpha^2 tan^2 theta ) - 1 ) / 2
// Height-correlated masking-shadowing is G2 = 1 / ( 1 + Lambda( v ) + Lambda( l ) ).
float SmithGGXLambda( float cosine, float alpha ) {
    float tangent2 = max( 1.0 - cosine * cosine, 0.0 ) / ( cosine * cosine );
    return ( sqrt( 1.0 + alpha * alpha * tangent2 ) - 1.0 ) * 0.5;
}

// Schlick's approximation with glTF's RGB F0 / F90 (no spectral IOR):
//   F( cos ) = F0 + ( F90 - F0 ) ( 1 - cos )^5
// Ref: https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#metal-brdf-and-dielectric-brdf
float3 FresnelSchlick( float3 f0, float cosine, float f90 = 1.0 ) {
    return f0 + ( f90 - f0 ) * pow( 1.0 - cosine, 5.0 );
}

// Specular Fresnel, blended towards the thin-film (iridescence) Fresnel by its factor.
float3 GetSurfaceFresnel( Surface surface, float cosine ) {
    float3 fresnel = FresnelSchlick( surface.mF0, cosine, surface.mF90 );
    if ( surface.mIridescence.x > 0.0 ) {
        fresnel = lerp( fresnel, GetIridescenceLayerFresnel( surface.mDielectricF0 * surface.mSpecularStrength, surface.mBase, surface.mMetallic, cosine, surface.mIridescence ), surface.mIridescence.x );
    }

    return fresnel;
}

// Energy left for the diffuse lobe after specular reflection: 1 - F, or the
// KHR_materials_specular scale when the material overrides specular.
float3 GetSurfaceDiffuseScale( Surface surface, float cosine ) {
    float3 scale = surface.mHasCustomSpecular ? float3( GetSpecularDiffuseScale( surface.mDielectricF0, surface.mSpecularStrength, cosine ) ) : 1.0 - FresnelSchlick( surface.mF0, cosine, surface.mF90 );
    if ( surface.mIridescence.x > 0.0 ) {
        float transmission = GetIridescenceDiffuseTransmission( surface.mDielectricF0 * surface.mSpecularStrength, cosine, surface.mIridescence );
        scale = lerp( scale, float3( transmission ), surface.mIridescence.x );
    }

    return scale;
}

// Probability of sampling the specular lobe instead of the diffuse one,
//   p_spec = Fs / ( Fs + Fd ),  Fs = max( F( n . v ) ),  Fd = max( base ) ( 1 - metallic ) ( 1 - Fs )
// clamped to [0.05, 0.95] so neither lobe is starved. SampleBSDF and EvaluateBSDF
// use the same value, keeping the mixture pdf exact.
float SpecularProbability( Surface surface, float3 view, uint lobes ) {
    if ( ( lobes & DIFFUSE ) == 0 || surface.mMetallic >= 1.0 || !any( surface.mBase > 0.0 ) ) {
        return 1.0;
    }

    if ( ( lobes & SPECULAR ) == 0 ) {
        return 0.0;
    }

    if ( surface.mF90 == 0.0 && surface.mIridescence.x == 0.0 ) {
        return 0.0;
    }

    float specular = saturate( MaxComponent( GetSurfaceFresnel( surface, saturate( dot( surface.mNormal, view ) ) ) ) );
    float diffuse = MaxComponent( surface.mBase ) * ( 1.0 - surface.mMetallic ) * ( 1.0 - specular );
    return clamp( specular / max( specular + diffuse, 1e-8 ), 0.05, 0.95 );
}

// Probability of sampling the sheen lobe: its albedo-weighted colour, clamped to
// [0.05, 0.9] so the base lobes always keep samples.
float GetSheenSamplingProbability( Surface surface, uint lobes ) {
    if ( ( lobes & SPECULAR ) == 0 || !any( surface.mSheenColor > 0.0 ) ) {
        return 0.0;
    }

    // Reserve base-lobe samples even for bright sheen. The mixture density in
    // EvaluateBSDF includes this same probability, so MIS remains consistent.
    float energy = surface.mSheenAlbedo * GetSheenLobeScale( surface.mSheenAlbedo, surface.mUseSimplerVisibilityTerm );
    return clamp( MaxComponent( surface.mSheenColor ) * energy, 0.05, 0.9 );
}

// Visible-normal (VNDF) sampling of GGX, Heitz 2018 as in PBRT:
//   1. stretch the view to the unit-roughness configuration: v_h = normalize( alpha v.xy, v.z )
//   2. sample a uniform disk point, warp its y towards the visible half:
//        y' = lerp( sqrt( 1 - x^2 ), y, ( 1 + v_h.z ) / 2 )
//   3. lift it to the hemisphere around v_h and unstretch: h = normalize( alpha n.xy, n.z )
// Only normals visible from v are generated, so grazing views waste no samples.
// Ref: https://jcgt.org/published/0007/04/01/
float3 SampleTrowbridgeReitzGGXVisibleNormal( float3 view, float alpha, float2 sample ) {
    float3 stretched = normalize( float3( alpha * view.xy, view.z ) );
    float3 tangent = stretched.z < kShadingFramePoleCosine
                         ? normalize( cross( float3( 0, 0, 1 ), stretched ) )
                         : float3( 1, 0, 0 );
    float3 bitangent = cross( stretched, tangent );

    float radius = sqrt( sample.x );
    float phi = 2.0 * PI * sample.y;
    float2 disk = radius * float2( cos( phi ), sin( phi ) );
    float height = sqrt( max( 0.0, 1.0 - disk.x * disk.x ) );
    disk.y = lerp( height, disk.y, ( 1.0 + stretched.z ) * 0.5 );

    float z = sqrt( max( 0.0, 1.0 - dot( disk, disk ) ) );
    float3 normal = disk.x * tangent + disk.y * bitangent + z * stretched;
    return normalize( float3( alpha * normal.xy, max( normal.z, 1e-6 ) ) );
}

#include "PathTracing_Optics.slang"

// BSDF value f( v, l ) and mixture pdf for the selected lobes:
//
//   f   = F D G2 / ( 4 (n.v)(n.l) )  +  ( 1 - metallic ) diffuseScale base / pi  [+ sheen]
//   pdf = p_spec D / ( 4 (n.v)( 1 + Lambda( v ) ) )  +  ( 1 - p_spec ) (n.l) / pi
//
// The specular pdf is the VNDF density D_v( h ) = G1( v ) D( h ) (v.h) / (n.v)
// converted from half vector to reflected direction (dh/dl = 1 / ( 4 v.h )).
// Media use the phase function; subsurface exits use a cosine lobe weighted by
// the normalized Fresnel BSSRDF exit term.
float3 EvaluateBSDF( Surface surface, float3 view, float3 light, out float pdf, uint lobes = ALL_LOBES ) {
    pdf = 0.0;
    if ( surface.mModel == MATERIAL_MEDIUM ) {
        pdf = HenyeyGreensteinPhaseFunction( dot( view, light ), surface.mAnisotropy );
        return float3( pdf );
    }
    if ( surface.mIsSubsurfaceExit ) {
        float cosine = dot( surface.mNormal, light );
        if ( cosine <= 0.0 || dot( surface.mGeometricNormal, light ) <= 0.0 ) {
            return float3( 0 );
        }
        pdf = cosine * INV_PI;
        return float3( EvaluateNormalizedFresnelBSSRDF( surface.mIOR, cosine ) );
    }
    if ( surface.mModel == MATERIAL_SUBSURFACE || surface.mModel == MATERIAL_DIELECTRIC ) {
        return EvaluateDielectric( surface, view, light, pdf );
    }
    if ( surface.mModel == MATERIAL_UNLIT || ( surface.mModel == MATERIAL_CONDUCTOR && surface.mRoughness <= kSmoothInterfaceRoughness ) ) {
        return float3( 0 );
    }
    float nDotV = dot( surface.mNormal, view );
    float nDotL = dot( surface.mNormal, light );
    if ( nDotV <= 0.0 || nDotL <= 0.0 || dot( surface.mGeometricNormal, view ) <= 0.0 ||
         dot( surface.mGeometricNormal, light ) <= 0.0 || dot( view + light, view + light ) <= 1e-12 ) {
        return float3( 0.0 );
    }

    float3 halfVector = normalize( view + light );
    float nDotH = saturate( dot( surface.mNormal, halfVector ) );
    float vDotH = saturate( dot( view, halfVector ) );
    float alpha = max( surface.mRoughness * surface.mRoughness, kMinOpaqueGGXAlpha );
    float distribution = TrowbridgeReitzGGXDistribution( nDotH, alpha );
    float lambdaV = SmithGGXLambda( nDotV, alpha );
    float masking = 1.0 / ( 1.0 + lambdaV + SmithGGXLambda( nDotL, alpha ) );
    float probability = SpecularProbability( surface, view, lobes );

    // Visible-normal density converted to the sampled reflection direction.
    float specularPDF = distribution / ( 4.0 * nDotV * ( 1.0 + lambdaV ) );
    pdf = probability * specularPDF + ( 1.0 - probability ) * nDotL * INV_PI;
    float3 fresnel = surface.mModel == MATERIAL_CONDUCTOR ? FresnelConductor( vDotH, surface.mAbsorption, surface.mScattering ) * surface.mBase : GetSurfaceFresnel( surface, vDotH );
    float3 value = float3( 0.0 );
    if ( ( lobes & SPECULAR ) != 0 ) {
        value += fresnel * distribution * masking / ( 4.0 * nDotV * nDotL );
    }
    if ( ( lobes & DIFFUSE ) != 0 ) {
        float3 diffuseScale = GetSurfaceDiffuseScale( surface, vDotH );
        value += diffuseScale * ( 1.0 - surface.mMetallic ) * surface.mBase * INV_PI;
    }
    if ( any( surface.mSheenColor > 0.0 ) ) {
        value *= GetSheenBaseScale( surface.mSheenColor, surface.mSheenAlbedo, surface.mUseSimplerVisibilityTerm );
        if ( ( lobes & SPECULAR ) != 0 ) {
            value += surface.mSheenColor * GetSheenBRDF( nDotV, nDotL, nDotH, surface.mSheenRoughness, surface.mUseSimplerVisibilityTerm ) *
                GetSheenLobeScale( surface.mSheenAlbedo, surface.mUseSimplerVisibilityTerm );
        }
        float sheenProbability = GetSheenSamplingProbability( surface, lobes );
        float sheenPDF = GetSheenDistribution( nDotH, surface.mSheenRoughness ) * nDotH / max( 4.0 * vDotH, 1e-8 );
        pdf = lerp( pdf, sheenPDF, sheenProbability );
    }
    return value;
}

// Picks a lobe (sheen, specular or diffuse, with the probabilities above),
// samples a direction from it and returns f and the full mixture pdf for that
// direction, so the throughput update f cos / pdf stays unbiased whatever lobe
// produced the sample. Smooth conductors return a delta reflection.
BSDFSample SampleBSDF( Surface surface, float3 view, inout uint random, uint lobes = ALL_LOBES ) {
    BSDFSample result = ( BSDFSample )0;
    if ( surface.mModel == MATERIAL_MEDIUM ) {
        float2 sample = SamplePCG2D( random );
        result.mDirection = SampleHenyeyGreenstein( view, surface.mAnisotropy, sample );
        result.mPDF = HenyeyGreensteinPhaseFunction( dot( view, result.mDirection ), surface.mAnisotropy );
        result.mValue = float3( result.mPDF );
        return result;
    }
    if ( dot( surface.mNormal, view ) <= 0.0 || dot( surface.mGeometricNormal, view ) <= 0.0 ) {
        return result;
    }

    if ( !surface.mIsSubsurfaceExit && ( surface.mModel == MATERIAL_SUBSURFACE || surface.mModel == MATERIAL_DIELECTRIC ) ) {
        float choose = SamplePCG1D( random );
        float2 sample = SamplePCG2D( random );
        return SampleDielectric( surface, view, choose, sample );
    }
    if ( surface.mModel == MATERIAL_CONDUCTOR && surface.mRoughness <= kSmoothInterfaceRoughness ) {
        result.mDirection = reflect( -view, surface.mNormal );
        result.mValue = FresnelConductor( dot( surface.mNormal, view ), surface.mAbsorption, surface.mScattering ) * surface.mBase /
                       abs( dot( surface.mNormal, result.mDirection ) );
        result.mPDF = 1.0;
        result.mIsDelta = true;
        return result;
    }

    float choose = SamplePCG1D( random );
    float2 sample = SamplePCG2D( random );
    float sheenProbability = surface.mIsSubsurfaceExit ? 0.0 : GetSheenSamplingProbability( surface, lobes );
    if ( choose < sheenProbability ) {
        float3 normal = ToWorld( SampleSheenHalfVector( sample, surface.mSheenRoughness ), surface.mNormal );
        if ( dot( view, normal ) <= 0.0 ) {
            return result;
        }
        result.mDirection = reflect( -view, normal );
    }
    else if ( !surface.mIsSubsurfaceExit && ( choose - sheenProbability ) / max( 1.0 - sheenProbability, 1e-8 ) < SpecularProbability( surface, view, lobes ) ) {
        float3 normal = ToWorld( SampleTrowbridgeReitzGGXVisibleNormal( ToLocal( view, surface.mNormal ), max( surface.mRoughness * surface.mRoughness, kMinOpaqueGGXAlpha ), sample ), surface.mNormal );
        result.mDirection = reflect( -view, normal );
    }
    else {
        // Cosine-weighted diffuse sampling, as in PBRT's DiffuseBxDF.
        // https://pbr-book.org/4ed/Reflection_Models/Diffuse_Reflection
        float2 disk = SampleConcentricDisk( sample );
        result.mDirection = ToWorld( float3( disk, sqrt( max( 0.0, 1.0 - dot( disk, disk ) ) ) ), surface.mNormal );
    }
    result.mValue = EvaluateBSDF( surface, view, result.mDirection, result.mPDF, lobes );
    return result;
}
