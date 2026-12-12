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

// Scattering building blocks after PBRT v4, chapter 9 ( pbrt's util/scattering.h ). Directions are
// in the local shading frame: z is the shading normal, x and y span the tangent plane ( 9.1 ).
//
// Spherical geometry in that frame ( 3.8.3 ):
//
//   cos theta = w.z,   sin^2 theta = 1 - cos^2 theta,   tan^2 theta = sin^2 theta / cos^2 theta
//   cos phi = w.x / sin theta,   sin phi = w.y / sin theta

#pragma once

#include "Spectrum.slang"

static const float kPi = 3.14159265358979323846;
static const float kInvPi = 0.31830988618379067154;
static const float kTwoPi = 6.28318530717958647692;

// PBRT's TrowbridgeReitzDistribution::EffectivelySmooth: below this alpha the microfacet lobe is
// narrower than float precision can sample, so it is handled as a perfect specular interface.
static const float kSmoothAlpha = 1e-3;

// cos^4 theta below which D( wm ) is treated as zero ( grazing microfacets, PBRT's 1e-16 ).
static const float kMinCos4Theta = 1e-16;

// Above this cos theta the stretched view is the pole and any tangent will do.
static const float kPoleCosine = 0.99999;

// Smallest z of a sampled microfacet normal, so it never lies in the tangent plane.
static const float kMinMicrofacetZ = 1e-6;

// Path regularisation ( 13.4.2 ): lobes narrower than kRegularizeMaxAlpha are widened by
// kRegularizeWidening, kept within [ kRegularizeMinAlpha, kRegularizeMaxAlpha ].
static const float kRegularizeMaxAlpha = 0.3;
static const float kRegularizeMinAlpha = 0.1;
static const float kRegularizeWidening = 2.0;

float CosTheta( float3 w ) { return w.z; }
float Cos2Theta( float3 w ) { return w.z * w.z; }
float AbsCosTheta( float3 w ) { return abs( w.z ); }
float Sin2Theta( float3 w ) { return max( 0.0, 1.0 - Cos2Theta( w ) ); }
float SinTheta( float3 w ) { return sqrt( Sin2Theta( w ) ); }
float TanTheta( float3 w ) { return SinTheta( w ) / CosTheta( w ); }
float Tan2Theta( float3 w ) { return Sin2Theta( w ) / Cos2Theta( w ); }

float CosPhi( float3 w ) {
    float sinTheta = SinTheta( w );
    return sinTheta == 0.0 ? 1.0 : clamp( w.x / sinTheta, -1.0, 1.0 );
}

float SinPhi( float3 w ) {
    float sinTheta = SinTheta( w );
    return sinTheta == 0.0 ? 0.0 : clamp( w.y / sinTheta, -1.0, 1.0 );
}

bool SameHemisphere( float3 a, float3 b ) { return a.z * b.z > 0.0; }

// Mirror reflection of wo about n ( 9.3.1 ): wr = -wo + 2 ( wo . n ) n.
float3 Reflect( float3 wo, float3 n ) {
    return -wo + 2.0 * dot( wo, n ) * n;
}

/** Refraction of wi through the interface with normal n and relative index eta = n_t / n_i
 *  ( 9.3.2, Snell's law ):
 *
 *    sin^2 theta_t = sin^2 theta_i / eta^2,   wt = -wi / eta + ( cos theta_i / eta - cos theta_t ) n
 *
 *  wi arriving from below ( cos theta_i < 0 ) flips eta and n. Returns false under total internal
 *  reflection. etap receives the relative index actually used. */
bool Refract( float3 wi, float3 n, float eta, out float etap, out float3 wt ) {
    float cosTheta_i = dot( n, wi );

    if ( cosTheta_i < 0.0 ) {
        eta = 1.0 / eta;
        cosTheta_i = -cosTheta_i;
        n = -n;
    }

    float sin2Theta_i = max( 0.0, 1.0 - cosTheta_i * cosTheta_i );
    float sin2Theta_t = sin2Theta_i / ( eta * eta );
    etap = eta;
    wt = float3( 0.0 );

    if ( sin2Theta_t >= 1.0 ) {
        return false;
    }

    float cosTheta_t = sqrt( 1.0 - sin2Theta_t );
    wt = -wi / eta + ( cosTheta_i / eta - cosTheta_t ) * n;
    return true;
}

/** Fresnel reflectance of a dielectric interface ( 9.3.4 ), unpolarised:
 *
 *    r_par  = ( eta cos_i - cos_t ) / ( eta cos_i + cos_t )
 *    r_perp = ( cos_i - eta cos_t ) / ( cos_i + eta cos_t ),   F = ( r_par^2 + r_perp^2 ) / 2
 *
 *  A negative cosine means the light arrives from inside, so eta is inverted. */
float FrDielectric( float cosTheta_i, float eta ) {
    cosTheta_i = clamp( cosTheta_i, -1.0, 1.0 );

    if ( cosTheta_i < 0.0 ) {
        eta = 1.0 / eta;
        cosTheta_i = -cosTheta_i;
    }

    float sin2Theta_i = 1.0 - cosTheta_i * cosTheta_i;
    float sin2Theta_t = sin2Theta_i / ( eta * eta );

    if ( sin2Theta_t >= 1.0 ) {
        return 1.0;
    }

    float cosTheta_t = sqrt( max( 0.0, 1.0 - sin2Theta_t ) );
    float parallel = ( eta * cosTheta_i - cosTheta_t ) / ( eta * cosTheta_i + cosTheta_t );
    float perpendicular = ( cosTheta_i - eta * cosTheta_t ) / ( cosTheta_i + eta * cosTheta_t );
    return 0.5 * ( parallel * parallel + perpendicular * perpendicular );
}

// Complex arithmetic for conductor Fresnel ( float2 = real, imaginary ).
float2 ComplexMul( float2 a, float2 b ) { return float2( a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x ); }
float2 ComplexDiv( float2 a, float2 b ) {
    float scale = 1.0 / ( b.x * b.x + b.y * b.y );
    return float2( ( a.x * b.x + a.y * b.y ) * scale, ( a.y * b.x - a.x * b.y ) * scale );
}
float ComplexNorm( float2 a ) { return a.x * a.x + a.y * a.y; }

// Principal square root of a complex number.
float2 ComplexSqrt( float2 z ) {
    float n = sqrt( sqrt( ComplexNorm( z ) ) );

    if ( n == 0.0 ) {
        return float2( 0.0 );
    }

    float t1 = sqrt( 0.5 * ( n * n + abs( z.x ) ) );
    float t2 = 0.5 * z.y / t1;

    if ( z.x >= 0.0 ) {
        return float2( t1, t2 );
    }

    return float2( abs( t2 ), t1 * ( z.y >= 0.0 ? 1.0 : -1.0 ) );
}

/** Fresnel reflectance of a conductor with complex index eta + i k ( 9.3.6, FrComplex ): the
 *  dielectric formula evaluated with complex arithmetic. */
float FrComplex( float cosTheta_i, float eta, float k ) {
    cosTheta_i = clamp( cosTheta_i, 0.0, 1.0 );
    float2 complexEta = float2( eta, k );
    float sin2Theta_i = 1.0 - cosTheta_i * cosTheta_i;
    float2 sin2Theta_t = ComplexDiv( float2( sin2Theta_i, 0.0 ), ComplexMul( complexEta, complexEta ) );
    float2 cosTheta_t = ComplexSqrt( float2( 1.0, 0.0 ) - sin2Theta_t );
    float2 cosine = float2( cosTheta_i, 0.0 );

    float2 parallel = ComplexDiv( ComplexMul( complexEta, cosine ) - cosTheta_t, ComplexMul( complexEta, cosine ) + cosTheta_t );
    float2 perpendicular = ComplexDiv( cosine - ComplexMul( complexEta, cosTheta_t ), cosine + ComplexMul( complexEta, cosTheta_t ) );
    return 0.5 * ( ComplexNorm( parallel ) + ComplexNorm( perpendicular ) );
}

// FrComplex at each wavelength ( PBRT's SampledSpectrum overload ).
SampledSpectrum FrComplex( float cosTheta_i, SampledSpectrum eta, SampledSpectrum k ) {
    return SampledSpectrum( FrComplex( cosTheta_i, eta.x, k.x ), FrComplex( cosTheta_i, eta.y, k.y ),
        FrComplex( cosTheta_i, eta.z, k.z ), FrComplex( cosTheta_i, eta.w, k.w ) );
}

/** Trowbridge-Reitz ( GGX ) microfacet distribution with anisotropic roughness ( 9.6 ). */
struct TrowbridgeReitzDistribution {
    float mAlphaX;
    float mAlphaY;

    bool EffectivelySmooth() {
        return max( mAlphaX, mAlphaY ) < kSmoothAlpha;
    }

    /** D( wm ) = 1 / ( pi alpha_x alpha_y cos^4 theta_m ( 1 + e )^2 ),
     *  e = tan^2 theta_m ( cos^2 phi_m / alpha_x^2 + sin^2 phi_m / alpha_y^2 )   ( 9.6.1 ) */
    float D( float3 wm ) {
        float tan2Theta = Tan2Theta( wm );

        if ( isinf( tan2Theta ) || isnan( tan2Theta ) ) {
            return 0.0;
        }

        float cos4Theta = Cos2Theta( wm ) * Cos2Theta( wm );

        if ( cos4Theta < kMinCos4Theta ) {
            return 0.0;
        }

        float e = tan2Theta * ( CosPhi( wm ) * CosPhi( wm ) / ( mAlphaX * mAlphaX ) + SinPhi( wm ) * SinPhi( wm ) / ( mAlphaY * mAlphaY ) );
        return 1.0 / ( kPi * mAlphaX * mAlphaY * cos4Theta * ( 1.0 + e ) * ( 1.0 + e ) );
    }

    /** Smith's Lambda( w ) = ( sqrt( 1 + alpha^2 tan^2 theta ) - 1 ) / 2, with
     *  alpha^2 = cos^2 phi alpha_x^2 + sin^2 phi alpha_y^2   ( 9.6.2 ) */
    float Lambda( float3 w ) {
        float tan2Theta = Tan2Theta( w );

        if ( isinf( tan2Theta ) || isnan( tan2Theta ) ) {
            return 0.0;
        }

        float alpha2 = CosPhi( w ) * CosPhi( w ) * mAlphaX * mAlphaX + SinPhi( w ) * SinPhi( w ) * mAlphaY * mAlphaY;
        return ( sqrt( 1.0 + alpha2 * tan2Theta ) - 1.0 ) * 0.5;
    }

    // Masking G1( w ) = 1 / ( 1 + Lambda( w ) ); height-correlated masking-shadowing
    // G( wo, wi ) = 1 / ( 1 + Lambda( wo ) + Lambda( wi ) )   ( 9.6.3 ).
    float G1( float3 w ) { return 1.0 / ( 1.0 + Lambda( w ) ); }
    float G( float3 wo, float3 wi ) { return 1.0 / ( 1.0 + Lambda( wo ) + Lambda( wi ) ); }

    /** Distribution of visible normals D_w( wm ) = G1( w ) max( 0, w . wm ) D( wm ) / cos theta
     *  ( 9.6.4 ), which is also the pdf of Sample_wm. */
    float D( float3 w, float3 wm ) {
        return G1( w ) / AbsCosTheta( w ) * D( wm ) * abs( dot( w, wm ) );
    }

    float PDF( float3 w, float3 wm ) { return D( w, wm ); }

    /** Samples a visible normal ( 9.6.4 ): stretch w to the unit-roughness configuration, sample a
     *  point on the projected hemisphere ( a disk warped towards the visible half ), lift it and
     *  unstretch. */
    float3 Sample_wm( float3 w, float2 u ) {
        float3 wh = normalize( float3( mAlphaX * w.x, mAlphaY * w.y, w.z ) );

        if ( wh.z < 0.0 ) {
            wh = -wh;
        }

        float3 t1 = wh.z < kPoleCosine ? normalize( cross( float3( 0.0, 0.0, 1.0 ), wh ) ) : float3( 1.0, 0.0, 0.0 );
        float3 t2 = cross( wh, t1 );

        // Uniform disk point ( polar mapping, A.5.1 ), warped so the hemisphere visible from wh
        // projects onto it: p.y = lerp( sqrt( 1 - p.x^2 ), p.y, ( 1 + wh.z ) / 2 ).
        float radius = sqrt( u.x );
        float theta = kTwoPi * u.y;
        float2 p = radius * float2( cos( theta ), sin( theta ) );
        float h = sqrt( max( 0.0, 1.0 - p.x * p.x ) );
        p.y = lerp( h, p.y, ( 1.0 + wh.z ) * 0.5 );

        float pz = sqrt( max( 0.0, 1.0 - dot( p, p ) ) );
        float3 nh = p.x * t1 + p.y * t2 + pz * wh;
        return normalize( float3( mAlphaX * nh.x, mAlphaY * nh.y, max( kMinMicrofacetZ, nh.z ) ) );
    }

    // Path regularisation ( 13.4.2 ): widen near-specular lobes after diffuse bounces.
    [mutating]
    void Regularize() {
        if ( mAlphaX < kRegularizeMaxAlpha ) {
            mAlphaX = clamp( kRegularizeWidening * mAlphaX, kRegularizeMinAlpha, kRegularizeMaxAlpha );
        }

        if ( mAlphaY < kRegularizeMaxAlpha ) {
            mAlphaY = clamp( kRegularizeWidening * mAlphaY, kRegularizeMinAlpha, kRegularizeMaxAlpha );
        }
    }
};
