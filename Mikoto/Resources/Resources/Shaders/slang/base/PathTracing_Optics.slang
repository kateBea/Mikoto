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
float DielectricFresnel( float cosine, float eta ) {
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
float3 ConductorFresnel( float cosine, float3 eta, float3 k ) {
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
bool DielectricRefract( float3 view, float3 normal, float eta, out float3 direction ) {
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
    float exact = DielectricFresnel( cosine, eta );
    if ( !surface.mCustomSpecular || exact >= 1.0 ) {
        return float3( exact );
    }
    return GetSpecularFresnel( surface.mDielectricF0 * surface.mSpecularStrength,
        surface.mSpecularStrength, cosine );
}

float NormalizedFresnel( float eta, float cosine ) {
    // PBRT NormalizedFresnelBxDF, including its radiance-mode eta^2 factor.
    // https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bxdfs.h
    float inverse = 1.0 / eta;
    float moment = 0.45966 + inverse * ( -1.73965 + inverse * ( 3.37668 +
        inverse * ( -3.904945 + inverse * ( 2.49277 - 0.68441 * inverse ) ) ) );
    return ( 1.0 - DielectricFresnel( cosine, eta ) ) * eta * eta / ( PI * ( 1.0 - 2.0 * moment ) );
}

float3 EvaluateDielectric( Surface s, float3 view, float3 light, out float pdf ) {
    pdf = 0.0;
    if ( s.mThinWalled || s.mRoughness <= 0.01 || s.mIOR == 1.0 ) {
        return float3( 0 );
    }

    float nv = dot( s.mNormal, view );
    float nl = dot( s.mNormal, light );
    // Reject paths that go through the wrong side of the geometric surface.
    bool reflection = nl > 0.0;
    if ( nv <= 0.0 || nl == 0.0 || ( dot( s.mGeometricNormal, light ) > 0.0 ) != reflection ) {
        return float3( 0 );
    }
    float eta = s.mFrontFace ? s.mIOR : 1.0 / s.mIOR;
    // Reflection and transmission use different microfacet half-vectors.
    float3 halfVector = view + light * ( reflection ? 1.0 : eta );
    if ( dot( halfVector, halfVector ) < 1e-20 ) {
        return float3( 0 );
    }
    halfVector = normalize( halfVector );
    if ( dot( halfVector, s.mNormal ) < 0.0 ) {
        halfVector = -halfVector;
    }
    float vh = dot( view, halfVector );
    float lh = dot( light, halfVector );
    if ( vh <= 0.0 || ( reflection ? lh <= 0.0 : lh >= 0.0 ) ) {
        return float3( 0 );
    }

    float alpha = max( s.mRoughness * s.mRoughness, 1e-6 );
    float distribution = Distribution( dot( s.mNormal, halfVector ), alpha );
    float g1 = 1.0 / ( 1.0 + Lambda( nv, alpha ) );
    float masking = 1.0 / ( 1.0 + Lambda( nv, alpha ) + Lambda( abs( nl ), alpha ) );
    float3 fresnel = GetDielectricReflection( s, vh, eta );
    float reflected = MaxComponent( fresnel );
    float transmitted = ( 1.0 - reflected ) * s.mTransmission;
    float sum = reflected + transmitted;
    if ( sum <= 0.0 ) {
        return float3( 0 );
    }
    float normalPDF = distribution * g1 * vh / nv;
    if ( reflection ) {
        pdf = normalPDF * ( reflected / sum ) / ( 4.0 * vh );
        return fresnel * distribution * masking / ( 4.0 * nv * abs( nl ) );
    }

    float denominator = lh + vh / eta;
    denominator *= denominator;
    if ( denominator <= 1e-20 ) {
        return float3( 0 );
    }
    pdf = normalPDF * ( transmitted / sum ) * abs( lh ) / denominator;
    float value = transmitted * distribution * masking * abs( lh * vh / ( nl * nv * denominator ) );
    return float3( value / ( eta * eta ) );
}

// Choose reflection or transmission according to the dielectric lobe probabilities. Refraction
// carries the eta/throughput correction expected by the integrator.
BSDFSample SampleDielectric( Surface s, float3 view, float choose, float2 sample ) {
    BSDFSample result = ( BSDFSample )0;
    float eta = s.mFrontFace || s.mThinWalled ? s.mIOR : 1.0 / s.mIOR;
    bool smooth = s.mThinWalled || s.mRoughness <= 0.01 || s.mIOR == 1.0;
    float3 normal = smooth ? s.mNormal : ToWorld( SampleVisibleNormal(
        ToLocal( view, s.mNormal ), s.mRoughness * s.mRoughness, sample ), s.mNormal );
    float cosine = dot( normal, view );
    if ( cosine <= 0.0 ) {
        return result;
    }
    float3 reflectionColor = GetDielectricReflection( s, cosine, eta );
    if ( s.mThinWalled ) {
        // PBRT ThinDielectricBxDF sums the internal reflections of a thin sheet.
        reflectionColor = 2.0 * reflectionColor / ( 1.0 + reflectionColor );
    }
    // Sample with the largest RGB reflection; throughput retains its colour.
    // Both evaluation and sampling use this scalar probability and transmission.
    float reflected = MaxComponent( reflectionColor );
    float transmitted = ( 1.0 - reflected ) * s.mTransmission;
    float sum = reflected + transmitted;
    if ( sum <= 0.0 ) {
        return result;
    }

    result.mTransmitted = choose >= reflected / sum;
    if ( result.mTransmitted ) {
        if ( s.mThinWalled ) {
            result.mDirection = -view;
        }
        else if ( !DielectricRefract( view, normal, eta, result.mDirection ) ) {
            return ( BSDFSample )0;
        }
    }
    else {
        result.mDirection = reflect( -view, normal );
    }

    if ( ( dot( s.mGeometricNormal, result.mDirection ) < 0.0 ) != result.mTransmitted ) {
        return ( BSDFSample )0;
    }
    result.mEta = result.mTransmitted && !s.mThinWalled ? eta : 1.0;
    result.mDelta = smooth;
    if ( smooth ) {
        float3 value = result.mTransmitted ? float3( transmitted ) : reflectionColor;
        result.mPDF = ( result.mTransmitted ? transmitted : reflected ) / sum;
        value /= abs( dot( s.mNormal, result.mDirection ) );
        if ( result.mTransmitted ) {
            value /= result.mEta * result.mEta;
        }
        result.mValue = value;
    }
    else {
        result.mValue = EvaluateDielectric( s, view, result.mDirection, result.mPDF );
    }
    return result;
}
