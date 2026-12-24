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

// The hair BSDF of Chiang et al. 2016, "A Practical and Controllable Hair and Fur Model for
// Production Path Tracing", as PBRT v4 implements it ( HairBxDF, 9.9 ).
//
// A fibre is a rough dielectric cylinder with absorbing interior. In its frame x runs along the
// fibre ( the tangent ), and y, z span the normal plane; theta is a direction's angle to that
// plane and phi its azimuth about x. h in [ -1, 1 ] is where the ray met the fibre's width,
// gamma_o = asin h. Light leaves after p internal paths ( R, TT, TRT, then the rest summed ):
//
//   f( wo, wi ) = sum_p M_p( theta_o, theta_i ) A_p( theta_o, h ) N_p( phi )  /  | cos theta_i |
//
//   M_p:  the longitudinal lobe, d'Eon et al. 2011's normalised form with variance v_p:
//         M = exp( -sin theta_i sin theta_o / v ) I0( cos theta_i cos theta_o / v ) / ( 2 v sinh( 1 / v ) ),
//         where the cuticle tilt alpha rotates theta_o by -2 alpha, alpha and 4 alpha for p = 0, 1, 2
//   A_p:  attenuation, Fresnel f and one pass's transmittance T = exp( -sigma_a 2 cos gamma_t / cos theta_t ):
//         A_0 = f, A_1 = ( 1 - f )^2 T, A_p = A_{p-1} T f, A_pMax = A_{pMax-1} f T / ( 1 - T f )
//   N_p:  the azimuthal lobe, a logistic of scale s about Phi( p ) = 2 p gamma_t - 2 gamma_o + p pi,
//         trimmed to [ -pi, pi ]
//
// with v_0 = ( 0.726 beta_m + 0.812 beta_m^2 + 3.7 beta_m^20 )^2, v_1 = v_0 / 4, v_2 = v_3 = 4 v_0 and
// s = sqrt( pi / 8 ) ( 0.265 beta_n + 1.194 beta_n^2 + 5.372 beta_n^22 ). Sampling picks p by
// A_p's share, theta_i from M_p and phi from N_p, and returns the full mixture pdf.

#pragma once

#include "Scattering.slang"
#include "Spectrum.slang"

static const uint kHairLobes = 3;// pMax: R, TT, TRT sampled; the rest folded into one isotropic term
static const float kHairSqrtPiOver8 = 0.626657069;
static const float kHairMinimumSample = 1e-5;
static const float kHairBesselSwitch = 12.0;
static const float kHairLowVariance = 0.1;
static const float kHairLog2 = 0.6931;

float HairSafeSqrt( float x ) {
    return sqrt( max( x, 0.0 ) );
}

float HairSafeASin( float x ) {
    return asin( clamp( x, -1.0, 1.0 ) );
}

// The modified Bessel function of the first kind, order 0, by its series.
float HairI0( float x ) {
    float value = 0.0;
    float x2i = 1.0;
    float factorial = 1.0;
    float powerOf4 = 1.0;

    for ( int i = 0; i < 10; ++i ) {
        if ( i > 1 ) {
            factorial *= float( i );
        }

        value += x2i / ( powerOf4 * factorial * factorial );
        x2i *= x * x;
        powerOf4 *= 4.0;
    }

    return value;
}

// log I0, with the asymptotic form for large x.
float HairLogI0( float x ) {
    if ( x > kHairBesselSwitch ) {
        return x + 0.5 * ( -log( kTwoPi ) + log( 1.0 / x ) + 1.0 / ( 8.0 * x ) );
    }

    return log( HairI0( x ) );
}

float HairMp( float cosTheta_i, float cosTheta_o, float sinTheta_i, float sinTheta_o, float v ) {
    float a = cosTheta_i * cosTheta_o / v;
    float b = sinTheta_i * sinTheta_o / v;

    if ( v <= kHairLowVariance ) {
        return exp( HairLogI0( a ) - b - 1.0 / v + kHairLog2 + log( 1.0 / ( 2.0 * v ) ) );
    }

    return exp( -b ) * HairI0( a ) / ( sinh( 1.0 / v ) * 2.0 * v );
}

float HairLogistic( float x, float s ) {
    x = abs( x );
    float e = exp( -x / s );
    return e / ( s * ( 1.0 + e ) * ( 1.0 + e ) );
}

float HairLogisticCDF( float x, float s ) {
    return 1.0 / ( 1.0 + exp( -x / s ) );
}

float HairTrimmedLogistic( float x, float s, float a, float b ) {
    return HairLogistic( x, s ) / ( HairLogisticCDF( b, s ) - HairLogisticCDF( a, s ) );
}

float HairSampleTrimmedLogistic( float u, float s, float a, float b ) {
    float k = HairLogisticCDF( b, s ) - HairLogisticCDF( a, s );
    float x = -s * log( 1.0 / ( u * k + HairLogisticCDF( a, s ) ) - 1.0 );
    return clamp( x, a, b );
}

float HairPhi( int p, float gamma_o, float gamma_t ) {
    return 2.0 * float( p ) * gamma_t - 2.0 * gamma_o + float( p ) * kPi;
}

float HairNp( float phi, int p, float s, float gamma_o, float gamma_t ) {
    float dphi = phi - HairPhi( p, gamma_o, gamma_t );

    // Wrap into [ -pi, pi ] ( a remainder, rather than PBRT's loops ).
    dphi = dphi - kTwoPi * floor( ( dphi + kPi ) / kTwoPi );
    return HairTrimmedLogistic( dphi, s, -kPi, kPi );
}

struct HairBSDF {
    float mH;
    float mEta;
    SampledSpectrum mSigmaA;
    float mBetaM;
    float mBetaN;
    float mV[kHairLobes + 1];
    float mS;
    float mSin2kAlpha[3];
    float mCos2kAlpha[3];

    // A_p for every lobe.
    void Ap( float cosTheta_o, SampledSpectrum T, out SampledSpectrum ap[kHairLobes + 1] ) {
        float cosGamma_o = HairSafeSqrt( 1.0 - mH * mH );
        float cosTheta = cosTheta_o * cosGamma_o;
        float f = FrDielectric( cosTheta, mEta );

        ap[0] = SampledSpectrum( f );
        ap[1] = ( 1.0 - f ) * ( 1.0 - f ) * T;

        for ( int p = 2; p < int( kHairLobes ); ++p ) {
            ap[p] = ap[p - 1] * T * f;
        }

        SampledSpectrum denominator = 1.0 - T * f;
        ap[kHairLobes] = select( denominator > 0.0, ap[kHairLobes - 1] * f * T / max( denominator, 1e-6 ), SampledSpectrum( 0.0 ) );
    }

    // One pass's transmittance through the fibre, for the refracted angles of wo.
    SampledSpectrum Transmittance( float sinTheta_o, float cosTheta_o, out float gamma_t ) {
        float sinTheta_t = sinTheta_o / mEta;
        float cosTheta_t = HairSafeSqrt( 1.0 - sinTheta_t * sinTheta_t );
        float etap = HairSafeSqrt( mEta * mEta - sinTheta_o * sinTheta_o ) / max( cosTheta_o, 1e-6 );
        float sinGamma_t = mH / etap;
        float cosGamma_t = HairSafeSqrt( 1.0 - sinGamma_t * sinGamma_t );
        gamma_t = HairSafeASin( sinGamma_t );
        return exp( -mSigmaA * ( 2.0 * cosGamma_t / max( cosTheta_t, 1e-6 ) ) );
    }

    // sin theta_o and cos theta_o rotated by the cuticle's tilt for lobe p.
    void TiltedAngles( int p, float sinTheta_o, float cosTheta_o, out float sinThetap_o, out float cosThetap_o ) {
        if ( p == 0 ) {
            sinThetap_o = sinTheta_o * mCos2kAlpha[1] - cosTheta_o * mSin2kAlpha[1];
            cosThetap_o = cosTheta_o * mCos2kAlpha[1] + sinTheta_o * mSin2kAlpha[1];
        }
        else if ( p == 1 ) {
            sinThetap_o = sinTheta_o * mCos2kAlpha[0] + cosTheta_o * mSin2kAlpha[0];
            cosThetap_o = cosTheta_o * mCos2kAlpha[0] - sinTheta_o * mSin2kAlpha[0];
        }
        else if ( p == 2 ) {
            sinThetap_o = sinTheta_o * mCos2kAlpha[2] + cosTheta_o * mSin2kAlpha[2];
            cosThetap_o = cosTheta_o * mCos2kAlpha[2] - sinTheta_o * mSin2kAlpha[2];
        }
        else {
            sinThetap_o = sinTheta_o;
            cosThetap_o = cosTheta_o;
        }

        cosThetap_o = abs( cosThetap_o );
    }

    // Each lobe's share of the attenuation averaged over the wavelengths.
    void ApPdf( float sinTheta_o, float cosTheta_o, SampledWavelengths lambda, out float pdf[kHairLobes + 1] ) {
        float gamma_t;
        SampledSpectrum T = Transmittance( sinTheta_o, cosTheta_o, gamma_t );
        SampledSpectrum ap[kHairLobes + 1];
        Ap( cosTheta_o, T, ap );

        float sum = 0.0;

        for ( int p = 0; p <= int( kHairLobes ); ++p ) {
            pdf[p] = lambda.Average( ap[p] );
            sum += pdf[p];
        }

        for ( int p = 0; p <= int( kHairLobes ); ++p ) {
            pdf[p] = sum > 0.0 ? pdf[p] / sum : 0.0;
        }
    }

    SampledSpectrum F( float3 wo, float3 wi ) {
        float sinTheta_o = wo.x;
        float cosTheta_o = HairSafeSqrt( 1.0 - sinTheta_o * sinTheta_o );
        float phi_o = atan2( wo.z, wo.y );
        float gamma_o = HairSafeASin( mH );

        float sinTheta_i = wi.x;
        float cosTheta_i = HairSafeSqrt( 1.0 - sinTheta_i * sinTheta_i );
        float phi_i = atan2( wi.z, wi.y );

        float gamma_t;
        SampledSpectrum T = Transmittance( sinTheta_o, cosTheta_o, gamma_t );
        SampledSpectrum ap[kHairLobes + 1];
        Ap( cosTheta_o, T, ap );

        float phi = phi_i - phi_o;
        SampledSpectrum sum = 0.0;

        for ( int p = 0; p < int( kHairLobes ); ++p ) {
            float sinThetap_o;
            float cosThetap_o;
            TiltedAngles( p, sinTheta_o, cosTheta_o, sinThetap_o, cosThetap_o );
            sum += HairMp( cosTheta_i, cosThetap_o, sinTheta_i, sinThetap_o, mV[p] ) * ap[p] * HairNp( phi, p, mS, gamma_o, gamma_t );
        }

        sum += HairMp( cosTheta_i, cosTheta_o, sinTheta_i, sinTheta_o, mV[kHairLobes] ) * ap[kHairLobes] / kTwoPi;

        if ( abs( wi.z ) > 0.0 ) {
            sum /= abs( wi.z );
        }

        return sum;
    }

    float Pdf( float3 wo, float3 wi, SampledWavelengths lambda ) {
        float sinTheta_o = wo.x;
        float cosTheta_o = HairSafeSqrt( 1.0 - sinTheta_o * sinTheta_o );
        float phi_o = atan2( wo.z, wo.y );
        float gamma_o = HairSafeASin( mH );

        float sinTheta_i = wi.x;
        float cosTheta_i = HairSafeSqrt( 1.0 - sinTheta_i * sinTheta_i );
        float phi_i = atan2( wi.z, wi.y );

        float apPdf[kHairLobes + 1];
        ApPdf( sinTheta_o, cosTheta_o, lambda, apPdf );

        float etap = HairSafeSqrt( mEta * mEta - sinTheta_o * sinTheta_o ) / max( cosTheta_o, 1e-6 );
        float gamma_t = HairSafeASin( mH / etap );
        float dphi = phi_i - phi_o;
        float pdf = 0.0;

        for ( int p = 0; p < int( kHairLobes ); ++p ) {
            float sinThetap_o;
            float cosThetap_o;
            TiltedAngles( p, sinTheta_o, cosTheta_o, sinThetap_o, cosThetap_o );
            pdf += HairMp( cosTheta_i, cosThetap_o, sinTheta_i, sinThetap_o, mV[p] ) * apPdf[p] * HairNp( dphi, p, mS, gamma_o, gamma_t );
        }

        pdf += HairMp( cosTheta_i, cosTheta_o, sinTheta_i, sinTheta_o, mV[kHairLobes] ) * apPdf[kHairLobes] / kTwoPi;
        return pdf;
    }

    /** wi for wo, from the lobe chosen with uc, theta from u.x, u.y and phi from the remapped uc. */
    float3 Sample( float3 wo, float uc, float2 u, SampledWavelengths lambda ) {
        float sinTheta_o = wo.x;
        float cosTheta_o = HairSafeSqrt( 1.0 - sinTheta_o * sinTheta_o );
        float phi_o = atan2( wo.z, wo.y );
        float gamma_o = HairSafeASin( mH );

        float apPdf[kHairLobes + 1];
        ApPdf( sinTheta_o, cosTheta_o, lambda, apPdf );

        // Pick p, then rescale uc within the chosen interval for reuse.
        int p = int( kHairLobes );
        float start = 0.0;

        for ( int lobe = 0; lobe < int( kHairLobes ); ++lobe ) {
            if ( uc < start + apPdf[lobe] ) {
                p = lobe;
                break;
            }

            start += apPdf[lobe];
        }

        uc = apPdf[p] > 0.0 ? saturate( ( uc - start ) / apPdf[p] ) : 0.0;

        float sinThetap_o;
        float cosThetap_o;
        TiltedAngles( p, sinTheta_o, cosTheta_o, sinThetap_o, cosThetap_o );

        // theta_i from M_p ( d'Eon et al. 2011, sampling ).
        float v = mV[p];
        float cosTheta = 1.0 + v * log( max( u.x, kHairMinimumSample ) + ( 1.0 - u.x ) * exp( -2.0 / v ) );
        float sinTheta = HairSafeSqrt( 1.0 - cosTheta * cosTheta );
        float cosPhi = cos( kTwoPi * u.y );
        float sinTheta_i = -cosTheta * sinThetap_o + sinTheta * cosPhi * cosThetap_o;
        float cosTheta_i = HairSafeSqrt( 1.0 - sinTheta_i * sinTheta_i );

        // phi_i from N_p.
        float etap = HairSafeSqrt( mEta * mEta - sinTheta_o * sinTheta_o ) / max( cosTheta_o, 1e-6 );
        float gamma_t = HairSafeASin( mH / etap );
        float dphi = p < int( kHairLobes ) ? HairPhi( p, gamma_o, gamma_t ) + HairSampleTrimmedLogistic( uc, mS, -kPi, kPi ) : kTwoPi * uc;
        float phi_i = phi_o + dphi;

        return float3( sinTheta_i, cosTheta_i * cos( phi_i ), cosTheta_i * sin( phi_i ) );
    }
};

/** HairBxDF's constructor: h across the fibre, eta, sigma_a, beta_m, beta_n and the tilt alpha in radians. */
HairBSDF MakeHairBSDF( float h, float eta, SampledSpectrum sigmaA, float betaM, float betaN, float alpha ) {
    HairBSDF bsdf;
    bsdf.mH = clamp( h, -1.0, 1.0 );
    bsdf.mEta = eta;
    bsdf.mSigmaA = sigmaA;
    bsdf.mBetaM = betaM;
    bsdf.mBetaN = betaN;

    float width = 0.726 * betaM + 0.812 * betaM * betaM + 3.7 * pow( betaM, 20.0 );
    bsdf.mV[0] = max( width * width, 1e-4 );
    bsdf.mV[1] = 0.25 * bsdf.mV[0];
    bsdf.mV[2] = 4.0 * bsdf.mV[0];

    for ( int p = 3; p <= int( kHairLobes ); ++p ) {
        bsdf.mV[p] = bsdf.mV[2];
    }

    bsdf.mS = max( kHairSqrtPiOver8 * ( 0.265 * betaN + 1.194 * betaN * betaN + 5.372 * pow( betaN, 22.0 ) ), 1e-4 );

    bsdf.mSin2kAlpha[0] = sin( alpha );
    bsdf.mCos2kAlpha[0] = HairSafeSqrt( 1.0 - bsdf.mSin2kAlpha[0] * bsdf.mSin2kAlpha[0] );

    for ( int i = 1; i < 3; ++i ) {
        bsdf.mSin2kAlpha[i] = 2.0 * bsdf.mCos2kAlpha[i - 1] * bsdf.mSin2kAlpha[i - 1];
        bsdf.mCos2kAlpha[i] = bsdf.mCos2kAlpha[i - 1] * bsdf.mCos2kAlpha[i - 1] - bsdf.mSin2kAlpha[i - 1] * bsdf.mSin2kAlpha[i - 1];
    }

    return bsdf;
}
