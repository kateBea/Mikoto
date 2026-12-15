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

// Metallic-roughness BRDF terms for raster shading. The direct-light BRDF is the
// Cook-Torrance microfacet model plus a diffuse lobe:
//
//   f( l, v ) = Diffuse + F( v.h ) G( l, v ) D( h ) / ( 4 (n.l)(n.v) )
//
// Each term is a separate function so alternative models can be swapped in.
//
// Ref: https://github.com/KhronosGroup/glTF-Sample-Viewer/blob/glTF-WebGL-PBR/shaders/pbr-frag.glsl
// https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#appendix-b-brdf-implementation

#pragma once

#include "Math_Helpers.slang"

// Inputs shared by every term of the shading equation.
struct PBRInfo {
    float mNdotL;// cos angle between normal and light direction
    float mNdotV;// cos angle between normal and view direction
    float mNdotH;// cos angle between normal and half vector
    float mLdotH;// cos angle between light direction and half vector
    float mVdotH;// cos angle between view direction and half vector

    float mPerceptualRoughness;// roughness value, as authored by the model creator (input to shader)
    float mMetalness;          // metallic value at the surface
    float3 mReflectance0;      // full reflectance color (normal incidence angle)
    float3 mReflectance90;     // reflectance color at grazing angle
    float mAlphaRoughness;     // roughness mapped to a more linear change in the roughness (proposed by [2])
    float3 mDiffuseColor;      // color contribution from diffuse lighting
    float3 mSpecularColor;     // color contribution from specular lighting
};

// Lambertian diffuse: f_d = c_diff / pi.
// Ref: Lambert's Photometria, https://archive.org/details/lambertsphotome00lambgoog
float3 Diffuse( PBRInfo pbrInputs ) {
    return pbrInputs.mDiffuseColor / PI_Value;
}

// Burley (Disney) diffuse, with retro-reflection at grazing angles on rough surfaces:
//
//   F_D90 = 1/2 + 2 alpha (l.h)^2
//   f_d   = c_diff / pi ( 1 + ( F_D90 - 1 )( 1 - n.l )^5 )( 1 + ( F_D90 - 1 )( 1 - n.v )^5 )
//
// (f90 below is F_D90 - 1.)
// Ref: Burley, "Physically-Based Shading at Disney", SIGGRAPH 2012, section 5.3
// http://blog.selfshadow.com/publications/s2012-shading-course/burley/s2012_pbs_disney_brdf_notes_v3.pdf
float3 DiffuseBurley( PBRInfo pbrInputs ) {
    float f90 = 2.0 * pbrInputs.mLdotH * pbrInputs.mLdotH * pbrInputs.mAlphaRoughness - 0.5;

    return ( pbrInputs.mDiffuseColor / PI_Value ) * ( 1.0 + f90 * pow( ( 1.0 - pbrInputs.mNdotL ), 5.0 ) ) *
           ( 1.0 + f90 * pow( ( 1.0 - pbrInputs.mNdotV ), 5.0 ) );
}

// Fresnel term F, Schlick's approximation:
//   F = R0 + ( R90 - R0 )( 1 - v.h )^5
float3 SpecularReflection( PBRInfo pbrInputs ) {
    return pbrInputs.mReflectance0 +
           ( pbrInputs.mReflectance90 - pbrInputs.mReflectance0 ) * pow( clamp( 1.0 - pbrInputs.mVdotH, 0.0, 1.0 ), 5.0 );
}

// Geometric attenuation G: separable Smith masking-shadowing for GGX, G = G1( l ) G1( v ),
//
//   G1( x ) = 2 (n.x) / ( (n.x) + sqrt( alpha^2 + ( 1 - alpha^2 )(n.x)^2 ) )
//
// Rougher surfaces shadow and mask more of their own microfacets.
float GeometricOcclusion( PBRInfo pbrInputs ) {
    float NdotL = pbrInputs.mNdotL;
    float NdotV = pbrInputs.mNdotV;
    float r = pbrInputs.mAlphaRoughness;

    float attenuationL = 2.0 * NdotL / ( NdotL + sqrt( r * r + ( 1.0 - r * r ) * ( NdotL * NdotL ) ) );
    float attenuationV = 2.0 * NdotV / ( NdotV + sqrt( r * r + ( 1.0 - r * r ) * ( NdotV * NdotV ) ) );
    return attenuationL * attenuationV;
}

// Normal distribution D: Trowbridge-Reitz (GGX),
//
//   D = alpha^2 / ( pi ( (n.h)^2 ( alpha^2 - 1 ) + 1 )^2 )
//
// as recommended in Epic's SIGGRAPH 2013 course notes.
// Ref: Trowbridge & Reitz, "Average Irregularity Representation of a Roughened Surface for Ray Reflection"
float MicrofacetDistribution( PBRInfo pbrInputs ) {
    float roughnessSq = pbrInputs.mAlphaRoughness * pbrInputs.mAlphaRoughness;
    float f = ( pbrInputs.mNdotH * roughnessSq - pbrInputs.mNdotH ) * pbrInputs.mNdotH + 1.0;
    return roughnessSq / ( PI_Value * f * f );
}

// Anisotropic GGX ( OpenPBR's specular_roughness_anisotropy a ): the lobe stretches along the
// tangent t, keeping alpha_t^2 + alpha_b^2 = 2 alpha^2 so the average roughness stays put:
//
//   alpha_t = alpha sqrt( 2 / ( 1 + ( 1 - a )^2 ) ),   alpha_b = ( 1 - a ) alpha_t
//
// https://academysoftwarefoundation.github.io/OpenPBR/
static const float kMinAnisotropicAlpha = 1e-3;

// The anisotropic lobe's frame: t along dP/du of the texture coordinates, made perpendicular to n
// and turned by @p rotation turns around it; b = n x t. Without a UV gradient t is any tangent.
//
//   dP/du = ( dP/dx dv/dy - dP/dy dv/dx ) / ( du/dx dv/dy - du/dy dv/dx )
void GetAnisotropicFrame( float3 n, float3 dPdx, float3 dPdy, float2 uvDx, float2 uvDy, float rotation,
    out float3 tangent, out float3 bitangent ) {
    float determinant = uvDx.x * uvDy.y - uvDy.x * uvDx.y;
    tangent = abs( determinant ) > 1e-12 ? ( dPdx * uvDy.y - dPdy * uvDx.y ) / determinant : float3( 0.0 );
    tangent -= n * dot( n, tangent );

    if ( dot( tangent, tangent ) < 1e-12 ) {
        tangent = abs( n.y ) < 0.99 ? cross( float3( 0, 1, 0 ), n ) : cross( float3( 1, 0, 0 ), n );
    }

    tangent = normalize( tangent );
    float angle = 2.0 * PI_Value * rotation;
    tangent = cos( angle ) * tangent + sin( angle ) * cross( n, tangent );
    bitangent = cross( n, tangent );
}

float2 GetAnisotropicAlphas( float alpha, float anisotropy ) {
    float along = alpha * sqrt( 2.0 / ( 1.0 + ( 1.0 - anisotropy ) * ( 1.0 - anisotropy ) ) );
    return max( float2( along, ( 1.0 - anisotropy ) * along ), kMinAnisotropicAlpha );
}

// D = 1 / ( pi alpha_t alpha_b ( (t.h / alpha_t)^2 + (b.h / alpha_b)^2 + (n.h)^2 )^2 ), written with
// m = ( alpha_b t.h, alpha_t b.h, alpha_t alpha_b n.h ) as alpha_t alpha_b w^2 / pi, w = alpha_t alpha_b / |m|^2.
// Burley, "Physically-Based Shading at Disney", SIGGRAPH 2012, appendix B.2.
float AnisotropicDistribution( float2 alphas, float NdotH, float TdotH, float BdotH ) {
    float area = alphas.x * alphas.y;
    float3 m = float3( alphas.y * TdotH, alphas.x * BdotH, area * NdotH );
    float w = area / max( dot( m, m ), 1e-12 );
    return area * w * w / PI_Value;
}

// Height-correlated Smith visibility V = G / ( 4 n.l n.v ) of the anisotropic lobe:
//
//   V = 1 / ( 2 ( n.l | ( alpha_t t.v, alpha_b b.v, n.v ) | + n.v | ( alpha_t t.l, alpha_b b.l, n.l ) | ) )
//
// Heitz, "Understanding the Masking-Shadowing Function in Microfacet-Based BRDFs", JCGT 3(2), 2014.
// https://jcgt.org/published/0003/02/03/
float AnisotropicVisibility( float2 alphas, float NdotV, float TdotV, float BdotV, float NdotL, float TdotL, float BdotL ) {
    float view = NdotL * length( float3( alphas.x * TdotV, alphas.y * BdotV, NdotV ) );
    float light = NdotV * length( float3( alphas.x * TdotL, alphas.y * BdotL, NdotL ) );
    return 0.5 / max( view + light, 1e-8 );
}
