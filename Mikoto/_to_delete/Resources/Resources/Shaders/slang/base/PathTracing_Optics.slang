// PBRT-derived portions: Copyright (c) 1998-2020 Matt Pharr, Wenzel Jakob,
// and Greg Humphreys. SPDX-License-Identifier: Apache-2.0

// Interfaces between media: exact dielectric and conductor Fresnel, Snell
// refraction, and the rough dielectric BSDF (reflection + transmission). Sampling
// keeps the interface orientation, the index ratio and the lobe probabilities
// identical to evaluation.
//
// Ref: https://pbr-book.org/4ed/Reflection_Models/Specular_Reflection_and_Transmission
// https://pbr-book.org/4ed/Reflection_Models/Dielectric_BSDF
// https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bxdfs.cpp

#pragma once

// Unpolarized dielectric Fresnel reflectance for relative index eta = n_t / n_i.
// A negative cosine means the ray arrives from inside, so eta is inverted:
//
//   sin^2 t = sin^2 i / eta^2            (Snell; >= 1 is total internal reflection)
//   r_par   = ( eta cos i - cos t ) / ( eta cos i + cos t )
//   r_perp  = ( cos i - eta cos t ) / ( cos i + eta cos t )
//   F       = ( r_par^2 + r_perp^2 ) / 2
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

// Conductor Fresnel for a complex index eta + i k, per RGB channel (no spectral
// conversion). With a^2 + b^2 = sqrt( ( eta^2 - k^2 - sin^2 )^2 + 4 eta^2 k^2 ):
//
//   R_s = ( a^2 + b^2 + cos^2 - 2 a cos ) / ( a^2 + b^2 + cos^2 + 2 a cos )
//   R_p = R_s ( cos^2 ( a^2 + b^2 ) + sin^4 - 2 a cos sin^2 ) / ( cos^2 ( a^2 + b^2 ) + sin^4 + 2 a cos sin^2 )
//   F   = ( R_s + R_p ) / 2
//
// Ref: https://pbr-book.org/4ed/Reflection_Models/Conductor_BRDF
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

// Snell refraction of the view direction about the oriented normal:
//   t = -v / eta + ( cos i / eta - cos t ) n,   cos t = sqrt( 1 - sin^2 i / eta^2 )
// Returns false on total internal reflection.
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

// Reflectance of a dielectric material: exact Fresnel (unit under total internal
// reflection), replaced by the KHR_materials_specular Fresnel when the material
// overrides it (that extension weights reflection, not the refraction angle),
// then blended towards the thin-film Fresnel by the iridescence factor.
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

// Exit lobe of a subsurface path (PBRT NormalizedFresnelBxDF, radiance mode):
//
//   f = ( 1 - F( cos ) ) eta^2 / ( pi ( 1 - 2 FM1( 1/eta ) ) )
//
// where FM1 is the first Fresnel moment, fitted as a 5th-degree polynomial in 1/eta.
// Ref: https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bxdfs.h
float EvaluateNormalizedFresnelBSSRDF( float eta, float cosine ) {
    float inverse = 1.0 / eta;
    float moment = 0.45966 + inverse * ( -1.73965 + inverse * ( 3.37668 +
        inverse * ( -3.904945 + inverse * ( 2.49277 - 0.68441 * inverse ) ) ) );
    return ( 1.0 - FresnelDielectric( cosine, eta ) ) * eta * eta / ( PI * ( 1.0 - 2.0 * moment ) );
}

// Rough dielectric BSDF (Walter et al. 2007). Reflection uses h = normalize( v + l );
// transmission uses the generalized half vector h = normalize( v + eta l ):
//
//   f_r = F D G2 / ( 4 |n.v| |n.l| )
//   f_t = ( 1 - F ) D G2 |l.h| |v.h| / ( |n.l| |n.v| ( l.h + v.h / eta )^2 ) / eta^2
//
// The pdf is the VNDF density times the lobe probability times the Jacobian of
// h -> l: 1 / ( 4 v.h ) for reflection, |l.h| / ( l.h + v.h / eta )^2 for transmission.
// Ref: https://www.cs.cornell.edu/~srm/publications/EGSR07-btdf.pdf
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

// Chooses reflection with probability R / ( R + T ), R = max( F ), T = ( 1 - R ) transmission,
// using the same scalar probabilities as EvaluateDielectric. Smooth interfaces
// return delta lobes; transmitted radiance is divided by eta^2 (radiance compresses
// entering a denser medium). Thin walls sum the sheet's internal reflections,
// R' = 2R / ( 1 + R ), and transmit straight through.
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
