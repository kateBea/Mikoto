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

// GGX/Fresnel math and matrix utilities used by surface and environment shading. Inputs are
// normalized directions and the roughness convention selected by each caller.

#pragma once

static const float2 invAtan = float2( 0.1591f, 0.3183f );// ( 1 / 2 pi, 1 / pi ) for equirectangular lookups.
static const float PI_Value = 3.1415926535897932384626433832795;
static const float EPSILON = 1.19e-07;

// GGX / Trowbridge-Reitz normal distribution, with alpha = roughness^2 for perceptual linearity:
//
//   D( h ) = alpha^2 / ( pi ( ( n.h )^2 ( alpha^2 - 1 ) + 1 )^2 )
float DistributionGGX( float NdotH, float roughness ) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH2 = NdotH * NdotH;

    float denom = NdotH2 * ( a2 - 1.0 ) + 1.0;
    denom = PI_Value * denom * denom;

    return a2 / denom;
}

// Smith masking-shadowing with the Schlick-GGX approximation, remapped for direct lighting:
//
//   k = ( roughness + 1 )^2 / 8,   G1( x ) = x / ( x ( 1 - k ) + k ),   G = G1( n.v ) G1( n.l )
float GeometrySmith( float NdotV, float NdotL, float roughness ) {
    float r = roughness + 1.0;
    float k = ( r * r ) / 8.0;

    float masking = NdotV / ( NdotV * ( 1.0 - k ) + k );
    float shadowing = NdotL / ( NdotL * ( 1.0 - k ) + k );

    return masking * shadowing;
}

// Schlick's Fresnel approximation: F = F0 + ( 1 - F0 ) ( 1 - cos theta )^5.
// The cosine is clamped to avoid precision errors past grazing.
float3 FresnelSchlick( float cosTheta, float3 F0 ) {
    return F0 + ( 1.0 - F0 ) * pow( clamp( 1.0 - cosTheta, 0.0, 1.0 ), 5.0 );
}

// The upper-left 3x3 of m with translation removed, for view rotations of a skybox.
float4x4 RemoveTranslation( float4x4 m ) {
    float3x3 r = float3x3( m[0].xyz, m[1].xyz, m[2].xyz );

    return float4x4( float4( r[0], 0.0 ), float4( r[1], 0.0 ), float4( r[2], 0.0 ), float4( 0.0, 0.0, 0.0, 1.0 ) );
}