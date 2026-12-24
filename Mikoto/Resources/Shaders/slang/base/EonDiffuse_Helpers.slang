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

// The energy-preserving Oren-Nayar diffuse BRDF ( EON ) of Portsmouth, Kutz and Hill, "EON: A
// Practical Energy-Preserving Rough Diffuse BRDF", JCGT 14(1), 2025, which OpenPBR uses for
// base_diffuse_roughness. It is Fujii's improved Oren-Nayar ( FON ) single scattering plus an
// analytic multiple-scattering lobe that returns the energy FON loses, with r in [0, 1]:
//
//   f      = rho / pi * A ( 1 + r s / t )  +  rho_ms / pi * ( 1 - E( mu_i ) ) ( 1 - E( mu_o ) ) / ( 1 - <E> )
//   A      = 1 / ( 1 + ( 1/2 - 2 / ( 3 pi ) ) r )
//   s      = w_i . w_o - mu_i mu_o,        t = max( mu_i, mu_o ) when s > 0, else 1
//   E( mu ) = A ( 1 + r G( mu ) ),         G( mu ) = sum_k=1..4 g_k ( 1 - mu )^k   ( FON's albedo, within 0.1% )
//   <E>    = A ( 1 + ( 2/3 - 28 / ( 15 pi ) ) r )
//   rho_ms = rho^2 <E> / ( 1 - rho ( 1 - <E> ) )
//
// At r = 0, A = 1 and E = 1, so it is exactly Lambert. Directions are in the shading frame
// ( z along the normal ); the caller keeps them on one side.

#pragma once

static const float kEonPi = 3.14159265358979323846;
static const float kEonConstant = 0.5 - 2.0 / ( 3.0 * kEonPi );
static const float kEonAverageConstant = 2.0 / 3.0 - 28.0 / ( 15.0 * kEonPi );

// Page's fit of FON's directional albedo ( the paper's g_1 to g_4 ).
static const float4 kEonAlbedoFit = float4( 0.0571085289, 0.491881867, -0.332181442, 0.0714429953 );

// Keeps 1 - E and 1 - <E> away from zero, as the paper's listing does.
static const float kEonEpsilon = 1e-7;

// The roughness-dependent factors; colour enters through rho and EonMultipleAlbedo.
struct EonTerms {
    float mSingle;  // f_ss = rho / pi * mSingle
    float mMultiple;// f_ms = rho_ms / pi * mMultiple
    float mAverage; // <E>
};

// E( mu ) for a white base.
float EonAlbedo( float mu, float roughness ) {
    float complement = 1.0 - saturate( mu );
    float g = complement * ( kEonAlbedoFit.x + complement * ( kEonAlbedoFit.y + complement * ( kEonAlbedoFit.z + complement * kEonAlbedoFit.w ) ) );
    return ( 1.0 + roughness * g ) / ( 1.0 + kEonConstant * roughness );
}

EonTerms GetEonTerms( float cosineIn, float cosineOut, float cosineBetween, float roughness ) {
    float a = 1.0 / ( 1.0 + kEonConstant * roughness );
    float s = cosineBetween - cosineIn * cosineOut;
    float sOverT = s > 0.0 ? s / max( max( cosineIn, cosineOut ), kEonEpsilon ) : s;

    EonTerms terms;
    terms.mSingle = a * ( 1.0 + roughness * sOverT );
    terms.mAverage = a * ( 1.0 + kEonAverageConstant * roughness );
    terms.mMultiple = max( kEonEpsilon, 1.0 - EonAlbedo( cosineIn, roughness ) ) * max( kEonEpsilon, 1.0 - EonAlbedo( cosineOut, roughness ) ) /
                      max( kEonEpsilon, 1.0 - terms.mAverage );
    return terms;
}

// rho_ms, per channel of a colour ( RGB or the path tracer's wavelengths ).
float3 EonMultipleAlbedo( float3 rho, float average ) {
    return rho * rho * average / max( 1.0 - rho * ( 1.0 - average ), kEonEpsilon );
}

float4 EonMultipleAlbedo( float4 rho, float average ) {
    return rho * rho * average / max( 1.0 - rho * ( 1.0 - average ), kEonEpsilon );
}

// The whole BRDF, f( w_i, w_o ), without the cosine.
float3 EvaluateEon( float3 rho, float roughness, float cosineIn, float cosineOut, float cosineBetween ) {
    EonTerms terms = GetEonTerms( cosineIn, cosineOut, cosineBetween, roughness );
    return ( rho * terms.mSingle + EonMultipleAlbedo( rho, terms.mAverage ) * terms.mMultiple ) / kEonPi;
}

float4 EvaluateEon( float4 rho, float roughness, float cosineIn, float cosineOut, float cosineBetween ) {
    EonTerms terms = GetEonTerms( cosineIn, cosineOut, cosineBetween, roughness );
    return ( rho * terms.mSingle + EonMultipleAlbedo( rho, terms.mAverage ) * terms.mMultiple ) / kEonPi;
}
