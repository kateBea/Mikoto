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

// Raster strands ( HairModule ): the draw's parameters, shared by Hair_Vert and
// Hair_Frag, and the far-field hair shading.

#pragma once

#include "Camera_Helpers.slang"
#include "Hair_Types.slang"
#include "Luminance.slang"

struct HairRasterParameters {
    uint64_t mPositions;
    uint64_t mGrooms;
    uint64_t mDensity;
    uint64_t mCamera;
    uint64_t mLights;
    uint64_t mShadows;
    uint mGroom;
    uint mDrawn;
    uint mStride;
    float mWidthScale;
    float mMinimumPixels;
    uint mLightCount;
    uint mShadowRecords;
    float mEnvironmentIntensity;
    uint4 mEnvironment;// irradiance cube, sampler, enabled
    uint mTransmittance;// the accumulated -ln( 1 - alpha ) target, read by the depth pass
    uint mStage;        // kTransparencyStage*: shade, or the transparency grid's occupancy and splat
    uint mActor;        // the groom's number in an actor mask ( HairActor_Frag )
};
MKT_DECLARE_PUSH_CONSTANT( HairRasterParameters, parameters );

// Varyings.
struct HairVaryings {
    float3 mWorld : TEXCOORD0;
    float3 mTangent : TEXCOORD1;
    float4 mStrand : TEXCOORD2;// coverage, position along the strand ( 0 root, 1 tip ), side across it ( -1, 1 ), unused
    float4 mPosition : SV_Position;
};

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
// h = cos( phi / 2 ) ( 1 + a ( 0.6 - 0.8 cos phi ) ). Multiple scattering inside the volume of
// hair adds a wrapped diffuse term tinted by sqrt( C ) ( Karis' Kajiya-Kay attenuation ). S
// already holds the cosine, so radiance is S times the incoming light.
// =================================================

static const float kHairMultipleScatter = 0.5;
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

float3 HairShading( float3 tangent, float3 light, float3 view, float3 color, float eta, float betaM, float alpha, float shadow ) {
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

    // Multiple scattering: a wrapped diffuse about the view-facing normal, whose tint deepens in
    // shadow.
    {
        float3 normal = normalize( view - tangent * sinThetaV + 1e-6 );
        float kajiya = 1.0 - abs( sinThetaL );
        float wrapped = saturate( ( dot( normal, light ) + 1.0 ) / 4.0 );
        float scatter = ( 1.0 / kHairPi ) * lerp( wrapped, kajiya, 0.33 ) * kHairMultipleScatter;
        float luminance = max( GetLuminance( color ), 1e-4 );
        float3 tint = pow( color / luminance, 1.0 - shadow );
        result += sqrt( color ) * scatter * tint;
    }

    return max( result, 0.0 );
}
