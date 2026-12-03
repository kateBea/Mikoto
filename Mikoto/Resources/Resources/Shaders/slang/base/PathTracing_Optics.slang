// PBRT-derived portions: Copyright (c) 1998-2020 Matt Pharr, Wenzel Jakob,
// and Greg Humphreys. SPDX-License-Identifier: Apache-2.0

// Dielectric and conductor Fresnel/refraction evaluation. Transmission sampling preserves the
// selected interface orientation, index-of-refraction ratio and lobe probability.

#pragma once

// Exact dielectric Fresnel, Snell refraction and rough transmission Jacobians.
// https://pbr-book.org/4ed/Reflection_Models/Specular_Reflection_and_Transmission
// https://pbr-book.org/4ed/Reflection_Models/Dielectric_BSDF
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bxdfs.cpp
// Evaluate reflection at an interface between two refractive indices. Total internal reflection
// returns unit reflectance.
float FresnelDielectric( float cosine, float eta ) {
    cosine = clamp( cosine, -1.0, 1.0 );
    if ( cosine < 0 ) {
        eta = 1.0 / eta;
        cosine = -cosine;
    }
    float sine2 = max( 0.0, 1.0 - cosine * cosine ) / ( eta * eta );
    if ( sine2 >= 1.0 ) {
        return 1.0;
    }
    float transmitted = sqrt( 1.0 - sine2 );
    float parallel = ( eta * cosine - transmitted ) / ( eta * cosine + transmitted );
    float perpendicular = ( cosine - eta * transmitted ) / ( cosine + eta * transmitted );
    return 0.5 * ( parallel * parallel + perpendicular * perpendicular );
}

// Complex-IOR Fresnel, evaluated per RGB channel. This is not a spectral conversion.
// https://pbr-book.org/4ed/Reflection_Models/Conductor_BRDF
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/util/scattering.h
// Evaluate wavelength-dependent metal reflectance from complex optical constants. Conductors
// reflect without a transmitted dielectric lobe.
float3 FresnelConductor( float cosine, float3 eta, float3 k ) {
    cosine = saturate( abs( cosine ) );
    float cosine2 = cosine * cosine;
    float sine2 = 1.0 - cosine2;
    float3 eta2 = eta * eta;
    float3 k2 = k * k;
    float3 t0 = eta2 - k2 - sine2;
    float3 a2b2 = sqrt( t0 * t0 + 4.0 * eta2 * k2 );
    float3 a = sqrt( max( float3( 0 ), 0.5 * ( a2b2 + t0 ) ) );
    float3 t1 = a2b2 + cosine2;
    float3 t2 = 2.0 * cosine * a;
    float3 rs = ( t1 - t2 ) / max( t1 + t2, float3( 1e-20 ) );
    float3 t3 = cosine2 * a2b2 + sine2 * sine2;
    float3 t4 = t2 * sine2;
    float3 rp = rs * ( t3 - t4 ) / max( t3 + t4, float3( 1e-20 ) );
    return 0.5 * ( rs + rp );
}

// Construct the transmitted direction using Snell law and detect total internal reflection. The
// caller supplies the correctly oriented interface normal and index ratio.
bool RefractSnell( float3 view, float3 normal, float eta, out float3 direction ) {
    float cosine = dot( normal, view );
    float sine2 = max( 0.0, 1.0 - cosine * cosine ) / ( eta * eta );
    direction = float3( 0 );
    if ( sine2 >= 1.0 ) {
        return false;
    }
    direction = -view / eta + ( cosine / eta - sqrt( 1.0 - sine2 ) ) * normal;
    return true;
}

// KHR_materials_specular weights reflection, not Snell's refraction angle.
// Keep total internal reflection physical when no transmitted direction exists.
float3 GetDielectricReflection( Surface surface, float cosine, float eta ) {
    float exact = FresnelDielectric( cosine, eta );
    if ( exact >= 1.0 ) {
        return float3( 1.0 );
    }

    float3 fresnel = surface.mHasCustomSpecular ? GetSpecularFresnel( surface.mDielectricF0 * surface.mSpecularStrength, surface.mSpecularStrength, cosine ) : float3( exact );
    if ( surface.mIridescence.x > 0.0 ) {
        // Reflection/transmission selection and evaluation consume this same
        // coloured Fresnel, retaining Snell directions and physical TIR.
        float3 film = EvaluateThinFilmFresnel( 1.0, surface.mIridescence.y, cosine, surface.mIridescence.z, surface.mDielectricF0 * surface.mSpecularStrength );
        fresnel = saturate( lerp( fresnel, film, surface.mIridescence.x ) );
    }

    return fresnel;
}

float EvaluateNormalizedFresnelBSSRDF( float eta, float cosine ) {
    // PBRT NormalizedFresnelBxDF, including its radiance-mode eta^2 factor.
    // https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bxdfs.h
    float inverse = 1.0 / eta;
    float moment = 0.45966 + inverse * ( -1.73965 + inverse * ( 3.37668 +
        inverse * ( -3.904945 + inverse * ( 2.49277 - 0.68441 * inverse ) ) ) );
    return ( 1.0 - FresnelDielectric( cosine, eta ) ) * eta * eta / ( PI * ( 1.0 - 2.0 * moment ) );
}

float3 EvaluateDielectric( Surface surface, float3 view, float3 light, out float pdf ) {
    pdf = 0.0;
    if ( surface.mIsThinWalled || surface.mRoughness <= kSmoothInterfaceRoughness || surface.mIOR == 1.0 ) {
        return float3( 0 );
    }

    float nDotV = dot( surface.mNormal, view );
    float nDotL = dot( surface.mNormal, light );
    // Reject paths that go through the wrong side of the geometric surface.
    bool isReflectionEvent = nDotL > 0.0;
    if ( nDotV <= 0.0 || nDotL == 0.0 || ( dot( surface.mGeometricNormal, light ) > 0.0 ) != isReflectionEvent ) {
        return float3( 0 );
    }
    float eta = surface.mIsFrontFace ? surface.mIOR : 1.0 / surface.mIOR;
    // Reflection and transmission use different microfacet half-vectors.
    float3 halfVector = view + light * ( isReflectionEvent ? 1.0 : eta );
    if ( dot( halfVector, halfVector ) < 1e-20 ) {
        return float3( 0 );
    }
    halfVector = normalize( halfVector );
    if ( dot( halfVector, surface.mNormal ) < 0.0 ) {
        halfVector = -halfVector;
    }
    float vDotH = dot( view, halfVector );
    float lDotH = dot( light, halfVector );
    if ( vDotH <= 0.0 || ( isReflectionEvent ? lDotH <= 0.0 : lDotH >= 0.0 ) ) {
        return float3( 0 );
    }

    float alpha = max( surface.mRoughness * surface.mRoughness, kMinDielectricGGXAlpha );
    float distribution = TrowbridgeReitzGGXDistribution( dot( surface.mNormal, halfVector ), alpha );
    float g1 = 1.0 / ( 1.0 + SmithGGXLambda( nDotV, alpha ) );
    float masking = 1.0 / ( 1.0 + SmithGGXLambda( nDotV, alpha ) + SmithGGXLambda( abs( nDotL ), alpha ) );
    float3 fresnel = GetDielectricReflection( surface, vDotH, eta );
    float reflected = MaxComponent( fresnel );
    float transmitted = ( 1.0 - reflected ) * surface.mTransmission;
    float sum = reflected + transmitted;
    if ( sum <= 0.0 ) {
        return float3( 0 );
    }
    float normalPDF = distribution * g1 * vDotH / nDotV;
    if ( isReflectionEvent ) {
        pdf = normalPDF * ( reflected / sum ) / ( 4.0 * vDotH );
        return fresnel * distribution * masking / ( 4.0 * nDotV * abs( nDotL ) );
    }

    float denominator = lDotH + vDotH / eta;
    denominator *= denominator;
    if ( denominator <= 1e-20 ) {
        return float3( 0 );
    }
    pdf = normalPDF * ( transmitted / sum ) * abs( lDotH ) / denominator;
    float value = transmitted * distribution * masking * abs( lDotH * vDotH / ( nDotL * nDotV * denominator ) );
    return float3( value / ( eta * eta ) );
}

// Choose reflection or transmission according to the dielectric lobe probabilities. Refraction
// carries the eta/throughput correction expected by the integrator.
BSDFSample SampleDielectric( Surface surface, float3 view, float choose, float2 sample ) {
    BSDFSample result = ( BSDFSample )0;
    float eta = surface.mIsFrontFace || surface.mIsThinWalled ? surface.mIOR : 1.0 / surface.mIOR;
    bool isSmoothInterface = surface.mIsThinWalled || surface.mRoughness <= kSmoothInterfaceRoughness || surface.mIOR == 1.0;
    float3 normal = isSmoothInterface ? surface.mNormal : ToWorld( SampleTrowbridgeReitzGGXVisibleNormal(
        ToLocal( view, surface.mNormal ), surface.mRoughness * surface.mRoughness, sample ), surface.mNormal );
    float cosine = dot( normal, view );
    if ( cosine <= 0.0 ) {
        return result;
    }
    float3 reflectionColor = GetDielectricReflection( surface, cosine, eta );
    if ( surface.mIsThinWalled ) {
        // PBRT ThinDielectricBxDF sums the internal reflections of a thin sheet.
        reflectionColor = 2.0 * reflectionColor / ( 1.0 + reflectionColor );
    }
    // Sample with the largest RGB reflection; throughput retains its colour.
    // Both evaluation and sampling use this scalar probability and transmission.
    float reflected = MaxComponent( reflectionColor );
    float transmitted = ( 1.0 - reflected ) * surface.mTransmission;
    float sum = reflected + transmitted;
    if ( sum <= 0.0 ) {
        return result;
    }

    result.mIsTransmitted = choose >= reflected / sum;
    if ( result.mIsTransmitted ) {
        if ( surface.mIsThinWalled ) {
            result.mDirection = -view;
        }
        else if ( !RefractSnell( view, normal, eta, result.mDirection ) ) {
            return ( BSDFSample )0;
        }
    }
    else {
        result.mDirection = reflect( -view, normal );
    }

    if ( ( dot( surface.mGeometricNormal, result.mDirection ) < 0.0 ) != result.mIsTransmitted ) {
        return ( BSDFSample )0;
    }
    result.mEta = result.mIsTransmitted && !surface.mIsThinWalled ? eta : 1.0;
    result.mIsDelta = isSmoothInterface;
    if ( isSmoothInterface ) {
        float3 value = result.mIsTransmitted ? float3( transmitted ) : reflectionColor;
        result.mPDF = ( result.mIsTransmitted ? transmitted : reflected ) / sum;
        value /= abs( dot( surface.mNormal, result.mDirection ) );
        if ( result.mIsTransmitted ) {
            value /= result.mEta * result.mEta;
        }
        result.mValue = value;
    }
    else {
        result.mValue = EvaluateDielectric( surface, view, result.mDirection, result.mPDF );
    }
    return result;
}
