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
