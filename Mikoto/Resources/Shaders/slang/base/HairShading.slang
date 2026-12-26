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

// How a hair fibre scatters light, for raster strands and cards.

#pragma once

#include "Base.slang"

static const float kHairPi = 3.14159265;

// =================================================
// Far-field hair shading ( Karis 2016, "Physically Based Hair Shading in Unreal", an
// approximation of Marschner et al. 2003 with the Chiang roughness of PBRT ). With T the
// strand's tangent, theta the angles of L and V to the normal plane of T and phi the azimuth
// between them:
//
//   S = sum_p M_p( theta_i + theta_r - alpha_p ) N_p( phi ) A_p
//
//   M_p:  a Gaussian of width B_p in sin theta, B_R = B, B_TT = B / 2, B_TRT = 2 B, with B the
//         longitudinal standard deviation of PBRT's beta_m: 0.726 beta + 0.812 beta^2 + 3.7 beta^20
//   R:    N = cos( phi / 2 ) / 4,                   A = F( sqrt( ( 1 + V . L ) / 2 ) )
//   TT:   N = exp( -3.65 cos phi - 3.98 ),          A = ( 1 - F( h ) )^2 C^( sqrt( 1 - ( h a )^2 ) / ( 2 cos theta_d ) )
//   TRT:  N = exp( 17 cos phi - 16.78 ),            A = ( 1 - F )^2 F C^( 0.8 / cos theta_d )
//
// where C is the single-pass colour exp( -4 sigma_a ), a = 1 / eta' and h the TT offset
// h = cos( phi / 2 ) ( 1 + a ( 0.6 - 0.8 cos phi ) ). S already holds the cosine, so radiance is S times the
// incoming light.
//
// Light that met other hair first is worked out as Zinke et al. do ( 2008, "Dual Scattering Approximation for Fast
// Multiple Scattering in Hair" ). With n the fibres in front of the point, a_f and a_b what one fibre sends on and
// back, and a share exp( -n ) that met none:
//
//   S = exp( -n ) ( S_1 + B( 0 ) ) + ( 1 - exp( -n ) ) d a_f^n ( S_n + B( n ) )
//
//   S_n = G( B^2 ( 1 + n ) ) ( a_f w_f + a_b w_b ) / pi       what arrives already spread out
//   B( n ) = 2 d A_b G( B^2 ( 2 + n ) ) w_b / pi              what the hair around it sends back
//   A_b = a_b a_f^2 / ( 1 - a_f^2 ) + a_b^3 a_f^2 / ( 1 - a_f^2 )^3
//
// G is a Gaussian of that variance in sin theta_i + sin theta_r, d = 0.7 the usual density of hair, and
// w_b = ( 1 + cos phi ) / 2, w_f = 1 - w_b stand in for the paper's tables over the azimuth.
// =================================================

static const float kHairDensityFactor = 0.7;
static const uint kHairOffsets = 8;
static const float kHairMinimumWidth = 1e-3;

float HairGaussian( float width, float x ) {
    return exp( -0.5 * x * x / ( width * width ) ) / ( sqrt( 2.0 * kHairPi ) * width );
}

float HairFresnel( float cosTheta, float eta ) {
    float f0 = ( 1.0 - eta ) / ( 1.0 + eta );
    f0 *= f0;
    float m = 1.0 - saturate( cosTheta );
    return f0 + ( 1.0 - f0 ) * m * m * m * m * m;
}

float HairLongitudinalWidth( float betaM ) {
    float b2 = betaM * betaM;
    float b20 = pow( betaM, 20.0 );
    return max( 0.726 * betaM + 0.812 * b2 + 3.7 * b20, kHairMinimumWidth );
}

/** The light one fibre sends on and back, averaged over where across it the light arrives. */
struct HairAttenuation {
    float3 mForward;
    float3 mBackward;
};

float GetHairReflectance( float cosine, float eta ) {
    float sine2 = ( 1.0 - cosine * cosine ) / ( eta * eta );
    float refracted = sqrt( max( 1.0 - sine2, 0.0 ) );
    float parallel = ( eta * cosine - refracted ) / ( eta * cosine + refracted );
    float perpendicular = ( cosine - eta * refracted ) / ( cosine + eta * refracted );
    return 0.5 * ( parallel * parallel + perpendicular * perpendicular );
}

// The lobes of Chiang's model at normal incidence: lobe p leaves at the azimuth 2 p gamma_t - 2 gamma_o + p pi from
// where the light came.
HairAttenuation GetHairAttenuation( float3 color, float eta ) {
    HairAttenuation result;
    result.mForward = float3( 0.0 );
    result.mBackward = float3( 0.0 );
    float3 absorption = -0.25 * log( max( color, 1e-6 ) );

    for ( uint index = 0; index < kHairOffsets; ++index ) {
        float offset = ( float( index ) + 0.5 ) / float( kHairOffsets );
        float outside = asin( offset );
        float inside = asin( offset / eta );
        float reflected = GetHairReflectance( cos( outside ), eta );
        float3 through = exp( -2.0 * cos( inside ) * absorption );
        float3 lobe = float3( reflected );

        for ( uint order = 0; order < 3; ++order ) {
            bool isForward = cos( 2.0 * float( order ) * inside - 2.0 * outside + float( order ) * kHairPi ) < 0.0;
            result.mForward += isForward ? lobe : float3( 0.0 );
            result.mBackward += isForward ? float3( 0.0 ) : lobe;
            lobe = order == 0 ? ( 1.0 - reflected ) * ( 1.0 - reflected ) * through : lobe * reflected * through;
        }

        float3 rest = lobe / max( 1.0 - reflected * through, 1e-3 );
        result.mForward += 0.5 * rest;
        result.mBackward += 0.5 * rest;
    }

    result.mForward = min( result.mForward / float( kHairOffsets ), 0.99 );
    result.mBackward /= float( kHairOffsets );
    return result;
}

/** @param crossings The fibres the light met on its way, on average. */
float3 HairShading( float3 tangent, float3 light, float3 view, float3 color, float eta, float betaM, float alpha,
    HairAttenuation attenuation, float crossings ) {
    float sinThetaL = clamp( dot( tangent, light ), -1.0, 1.0 );
    float sinThetaV = clamp( dot( tangent, view ), -1.0, 1.0 );
    float cosThetaD = cos( 0.5 * abs( asin( sinThetaV ) - asin( sinThetaL ) ) );

    float3 lp = light - sinThetaL * tangent;
    float3 vp = view - sinThetaV * tangent;
    float cosPhi = dot( lp, vp ) * rsqrt( dot( lp, lp ) * dot( vp, vp ) + 1e-4 );
    float cosHalfPhi = sqrt( saturate( 0.5 + 0.5 * cosPhi ) );

    float etaPrime = 1.19 / cosThetaD + 0.36 * cosThetaD;
    float width = HairLongitudinalWidth( betaM );
    float sum = sinThetaL + sinThetaV;
    float3 result = 0.0;

    // R: the cuticle reflection, shifted toward the root by 2 alpha.
    {
        float shift = -2.0 * alpha;
        float sa = sin( shift );
        float ca = cos( shift );
        float offset = 2.0 * sa * ( ca * cosHalfPhi * sqrt( 1.0 - sinThetaV * sinThetaV ) + sa * sinThetaV );
        float m = HairGaussian( width * sqrt( 2.0 ) * cosHalfPhi + kHairMinimumWidth, sum - offset );
        float n = 0.25 * cosHalfPhi;
        float f = HairFresnel( sqrt( saturate( 0.5 + 0.5 * dot( view, light ) ) ), eta );
        result += m * n * f;
    }

    // TT: transmitted through the fibre, forward scattering ( backlit hair glows ).
    {
        float m = HairGaussian( 0.5 * width, sum - alpha );
        float a = 1.0 / etaPrime;
        float h = cosHalfPhi * ( 1.0 + a * ( 0.6 - 0.8 * cosPhi ) );
        float f = HairFresnel( cosThetaD * sqrt( saturate( 1.0 - h * h ) ), eta );
        float3 t = pow( color, 0.5 * sqrt( saturate( 1.0 - ( h * a ) * ( h * a ) ) ) / cosThetaD );
        float n = exp( -3.65 * cosPhi - 3.98 );
        result += m * n * ( 1.0 - f ) * ( 1.0 - f ) * t;
    }

    // TRT: the coloured secondary highlight, shifted toward the tip by 4 alpha.
    {
        float m = HairGaussian( 2.0 * width, sum - 4.0 * alpha );
        float f = HairFresnel( cosThetaD * 0.5, eta );
        float3 t = pow( color, 0.8 / cosThetaD );
        float n = exp( 17.0 * cosPhi - 16.78 );
        result += m * n * ( 1.0 - f ) * ( 1.0 - f ) * f * t;
    }

    // Light that met other fibres, before this one or after it.
    float3 forward = attenuation.mForward;
    float3 backward = attenuation.mBackward;
    float3 squared = forward * forward;
    float3 left = 1.0 - squared;
    float3 returned = backward * squared / left + backward * backward * backward * squared / ( left * left * left );
    float back = 0.5 + 0.5 * cosPhi;
    float direct = exp( -crossings );
    float variance = width * width;
    float3 around = 2.0 * kHairDensityFactor * returned * ( back / kHairPi );
    float3 spread = HairGaussian( sqrt( variance * ( 1.0 + crossings ) ), sum ) / kHairPi * ( forward * ( 1.0 - back ) + backward * back );

    result = direct * ( result + around * HairGaussian( sqrt( 2.0 * variance ), sum ) ) +
        ( 1.0 - direct ) * kHairDensityFactor * pow( forward, crossings ) * ( spread + around * HairGaussian( sqrt( variance * ( 2.0 + crossings ) ), sum ) );
    return max( result, 0.0 );
}
