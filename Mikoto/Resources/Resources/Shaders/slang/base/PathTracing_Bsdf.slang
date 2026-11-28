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

// Evaluate and sample opaque-surface diffuse and GGX lobes. The sampled direction, PDF and
// throughput weight must describe the same mixture used by direct lighting.

#pragma once

#include "SheenLayer_Helpers.slang"

// Surface BSDFs and volume phase functions share the transport sampling interface.

// Evaluate and sample the same GGX visible-normal distribution so the BSDF
// and light-sampling PDFs can be compared in solid angle.
float Distribution( float cosine, float alpha ) {
    float cosine2 = cosine * cosine;
    float denominator = max( 1.0 - cosine2, 0.0 ) + cosine2 * alpha * alpha;
    return alpha * alpha / ( PI * denominator * denominator );
}

float Lambda( float cosine, float alpha ) {
    float tangent2 = max( 1.0 - cosine * cosine, 0.0 ) / ( cosine * cosine );
    return ( sqrt( 1.0 + alpha * alpha * tangent2 ) - 1.0 ) * 0.5;
}

float3 Fresnel( float3 f0, float cosine, float f90 = 1.0 ) {
    // glTF retains Schlick's RGB Fresnel approximation rather than spectral IORs.
    return f0 + ( f90 - f0 ) * pow( 1.0 - cosine, 5.0 );
}

float SpecularProbability( Surface s, float3 view, uint lobes ) {
    if ( ( lobes & DIFFUSE ) == 0 || s.mMetallic >= 1.0 || !any( s.mBase > 0.0 ) ) {
        return 1.0;
    }
    if ( ( lobes & SPECULAR ) == 0 ) {
        return 0.0;
    }

    if ( s.mF90 == 0.0 ) {
        return 0.0;
    }

    // The mixture is an engine material adapter; both SampleBSDF and its PDF use it.
    float specular = saturate( MaxComponent( Fresnel( s.mF0, saturate( dot( s.mNormal, view ) ), s.mF90 ) ) );
    float diffuse = MaxComponent( s.mBase ) * ( 1.0 - s.mMetallic ) * ( 1.0 - specular );
    return clamp( specular / max( specular + diffuse, 1e-8 ), 0.05, 0.95 );
}

float GetSheenSamplingProbability( Surface surface, uint lobes ) {
    if ( ( lobes & SPECULAR ) == 0 || !any( surface.mSheenColor > 0.0 ) ) {
        return 0.0;
    }
    // Reserve base-lobe samples even for bright sheen. The mixture density in
    // EvaluateBSDF includes this same probability, so MIS remains consistent.
    float energy = surface.mSheenAlbedo * GetSheenLobeScale( surface.mSheenAlbedo, surface.mUseSimplerVisibilityTerm );
    return clamp( MaxComponent( surface.mSheenColor ) * energy, 0.05, 0.9 );
}

// PBRT's Trowbridge-Reitz VNDF sampler and height-correlated masking-shadowing.
// https://pbr-book.org/4ed/Reflection_Models/Roughness_Using_Microfacet_Theory
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/util/scattering.h
// Sample a GGX microfacet normal visible from the incoming direction. Visible-normal sampling
// reduces wasted directions at grazing angles.
float3 SampleVisibleNormal( float3 view, float alpha, float2 sample ) {
    float3 stretched = normalize( float3( alpha * view.xy, view.z ) );
    float3 tangent = stretched.z < 0.99999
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

// Evaluate the selected lobe mixture and its directional PDF. Light-sampled connections need
// the same mixture weights as BSDF-sampled continuations.
float3 EvaluateBSDF( Surface s, float3 view, float3 light, out float pdf, uint lobes = ALL_LOBES ) {
    pdf = 0.0;
    if ( s.mModel == MATERIAL_MEDIUM ) {
        pdf = PhaseHG( dot( view, light ), s.mAnisotropy );
        return float3( pdf );
    }
    if ( s.mSubsurfaceExit ) {
        float cosine = dot( s.mNormal, light );
        if ( cosine <= 0.0 || dot( s.mGeometricNormal, light ) <= 0.0 ) {
            return float3( 0 );
        }
        pdf = cosine * INV_PI;
        return float3( NormalizedFresnel( s.mIOR, cosine ) );
    }
    if ( s.mModel == MATERIAL_SUBSURFACE || s.mModel == MATERIAL_DIELECTRIC ) {
        return EvaluateDielectric( s, view, light, pdf );
    }
    if ( s.mModel == MATERIAL_UNLIT || ( s.mModel == MATERIAL_CONDUCTOR && s.mRoughness <= 0.01 ) ) {
        return float3( 0 );
    }
    float nv = dot( s.mNormal, view );
    float nl = dot( s.mNormal, light );
    if ( nv <= 0.0 || nl <= 0.0 || dot( s.mGeometricNormal, view ) <= 0.0 ||
         dot( s.mGeometricNormal, light ) <= 0.0 || dot( view + light, view + light ) <= 1e-12 ) {
        return float3( 0.0 );
    }

    float3 halfVector = normalize( view + light );
    float nh = saturate( dot( s.mNormal, halfVector ) );
    float vh = saturate( dot( view, halfVector ) );
    float alpha = max( s.mRoughness * s.mRoughness, 0.000625 );
    float distribution = Distribution( nh, alpha );
    float lambdaV = Lambda( nv, alpha );
    float masking = 1.0 / ( 1.0 + lambdaV + Lambda( nl, alpha ) );
    float probability = SpecularProbability( s, view, lobes );

    // Visible-normal density converted to the sampled reflection direction.
    float specularPDF = distribution / ( 4.0 * nv * ( 1.0 + lambdaV ) );
    pdf = probability * specularPDF + ( 1.0 - probability ) * nl * INV_PI;
    float3 fresnel = s.mModel == MATERIAL_CONDUCTOR ? ConductorFresnel( vh, s.mAbsorption, s.mScattering ) * s.mBase : Fresnel( s.mF0, vh, s.mF90 );
    float3 value = float3( 0.0 );
    if ( ( lobes & SPECULAR ) != 0 ) {
        value += fresnel * distribution * masking / ( 4.0 * nv * nl );
    }
    if ( ( lobes & DIFFUSE ) != 0 ) {
        float3 diffuseScale = s.mCustomSpecular ? float3( GetSpecularDiffuseScale(
            s.mDielectricF0, s.mSpecularStrength, vh ) ) : 1.0 - fresnel;
        value += diffuseScale * ( 1.0 - s.mMetallic ) * s.mBase * INV_PI;
    }
    if ( any( s.mSheenColor > 0.0 ) ) {
        value *= GetSheenBaseScale( s.mSheenColor, s.mSheenAlbedo, s.mUseSimplerVisibilityTerm );
        if ( ( lobes & SPECULAR ) != 0 ) {
            value += s.mSheenColor * GetSheenBRDF( nv, nl, nh, s.mSheenRoughness, s.mUseSimplerVisibilityTerm ) *
                GetSheenLobeScale( s.mSheenAlbedo, s.mUseSimplerVisibilityTerm );
        }
        float sheenProbability = GetSheenSamplingProbability( s, lobes );
        float sheenPDF = GetSheenDistribution( nh, s.mSheenRoughness ) * nh / max( 4.0 * vh, 1e-8 );
        pdf = lerp( pdf, sheenPDF, sheenProbability );
    }
    return value;
}

// Select a scattering lobe and sample a continuation direction. The returned value/PDF pair
// updates throughput while transmission metadata controls boundary handling.
BSDFSample SampleBSDF( Surface s, float3 view, inout uint random, uint lobes = ALL_LOBES ) {
    BSDFSample result = ( BSDFSample )0;
    if ( s.mModel == MATERIAL_MEDIUM ) {
        float2 sample = Random2D( random );
        result.mDirection = SamplePhaseHG( view, s.mAnisotropy, sample );
        result.mPDF = PhaseHG( dot( view, result.mDirection ), s.mAnisotropy );
        result.mValue = float3( result.mPDF );
        return result;
    }
    if ( dot( s.mNormal, view ) <= 0.0 || dot( s.mGeometricNormal, view ) <= 0.0 ) {
        return result;
    }

    if ( !s.mSubsurfaceExit && ( s.mModel == MATERIAL_SUBSURFACE || s.mModel == MATERIAL_DIELECTRIC ) ) {
        float choose = Random( random );
        float2 sample = Random2D( random );
        return SampleDielectric( s, view, choose, sample );
    }
    if ( s.mModel == MATERIAL_CONDUCTOR && s.mRoughness <= 0.01 ) {
        result.mDirection = reflect( -view, s.mNormal );
        result.mValue = ConductorFresnel( dot( s.mNormal, view ), s.mAbsorption, s.mScattering ) * s.mBase /
                       abs( dot( s.mNormal, result.mDirection ) );
        result.mPDF = 1.0;
        result.mDelta = true;
        return result;
    }

    float choose = Random( random );
    float2 sample = Random2D( random );
    float sheenProbability = s.mSubsurfaceExit ? 0.0 : GetSheenSamplingProbability( s, lobes );
    if ( choose < sheenProbability ) {
        float3 normal = ToWorld( SampleSheenHalfVector( sample, s.mSheenRoughness ), s.mNormal );
        if ( dot( view, normal ) <= 0.0 ) {
            return result;
        }
        result.mDirection = reflect( -view, normal );
    }
    else if ( !s.mSubsurfaceExit && ( choose - sheenProbability ) / max( 1.0 - sheenProbability, 1e-8 ) < SpecularProbability( s, view, lobes ) ) {
        float3 normal = ToWorld( SampleVisibleNormal( ToLocal( view, s.mNormal ), max( s.mRoughness * s.mRoughness, 0.000625 ), sample ), s.mNormal );
        result.mDirection = reflect( -view, normal );
    }
    else {
        // Cosine-weighted diffuse sampling, as in PBRT's DiffuseBxDF.
        // https://pbr-book.org/4ed/Reflection_Models/Diffuse_Reflection
        float2 disk = SampleLensDisk( sample );
        result.mDirection = ToWorld( float3( disk, sqrt( max( 0.0, 1.0 - dot( disk, disk ) ) ) ), s.mNormal );
    }
    result.mValue = EvaluateBSDF( s, view, result.mDirection, result.mPDF, lobes );
    return result;
}
