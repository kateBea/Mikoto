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

#pragma once

#include "CompatibilityEnvironment.slang"

[[vk::binding( 17, 0 )]] Texture2D environmentAtlas : register( t17 );
[[vk::binding( 18, 0 )]] Texture2D environmentBRDF : register( t18 );

// The hemispherical average of Schlick's Fresnel is F0 + ( 1 - F0 ) / 21.
static const float kAverageFresnelWeight = 1.0 / 21.0;

float3 ReadFilteredEnvironment( float2 uv, uint layer, uint2 tileSize ) {
    uint stride = tileSize.y + 2u * kEnvironmentGutter;
    uint2 extent = uint2( tileSize.x + 2u * kEnvironmentGutter, stride * ( kEnvironmentSpecularLevels + 1u ) );
    float2 origin = float2( kEnvironmentGutter, layer * stride + kEnvironmentGutter );
    return environmentAtlas.SampleLevel( environmentSampler, ( origin + uv * float2( tileSize ) ) / float2( extent ), 0.0 ).rgb;
}

// The split-sum table's scale and bias ( A, B ): a white GGX lobe reflects E( mu, roughness ) = A + B of
// the light, and F0 A + B for normal reflectance F0.
// https://cdn2.unrealengine.com/Resources/files/2013SiggraphPresentationsNotes-26915738.pdf
float2 GetEnvironmentBRDF( float nDotV, float roughness ) {
#if defined( MKT_SUPPORT_OPENGL )
    float2 lutUV = float2( nDotV, roughness );
#else
    float2 lutUV = float2( nDotV, 1.0 - roughness );
#endif
    return environmentBRDF.SampleLevel( environmentSampler, lutUV, 0.0 ).rg;
}

// The compatibility renderer's one energy table is that split-sum table. Single-scattering GGX loses
// 1 - E of the light, which multiple scattering returns; for direct light the lobe is scaled by
//
//   1 + F0 ( 1 / E - 1 )
//
// ( Kulla and Conty's compensation in Filament's form ), so a white rough metal reflects all it receives.
// https://google.github.io/filament/Filament.html#materialsystem/improvingthebrdfs/energylossinspecularreflectance
float3 GetEnergyCompensation( float3 specular, float nDotV, float roughness ) {
    float2 brdf = GetEnvironmentBRDF( nDotV, roughness );
    float reflected = brdf.x + brdf.y;
    return reflected > 0.0 ? 1.0 + specular * ( 1.0 / reflected - 1.0 ) : float3( 1.0 );
}

// albedo: the base's diffuse colour ( base colour times one minus metalness ); specular: F0. Image
// lighting with Fdez-Aguera's multiple-scattering split sum: the single-scattered F_ss E_ss = F0 A + B,
// the lost E_ms = 1 - ( A + B ) returned at the average Fresnel F_avg = F0 + ( 1 - F0 ) / 21,
//
//   F_ms E_ms = F_ss E_ss F_avg E_ms / ( 1 - E_ms F_avg ),
//
// and the diffuse body lit by what neither reflects, 1 - ( F_ss E_ss + F_ms E_ms ).
// Fdez-Aguera, "A Multiple-Scattering Microfacet Model for Real-Time Image-Based Lighting", JCGT 8(1), 2019.
float3 GetCompatibilityIBL( float3 normal, float3 reflection, float nDotV, float roughness,
    float3 albedo, float3 specular, float source ) {
    uint width, height;
    environmentAtlas.GetDimensions( width, height );
    uint2 tileSize = uint2( width, height / ( kEnvironmentSpecularLevels + 1u ) ) - 2u * kEnvironmentGutter;
    float3 irradiance = ReadFilteredEnvironment( EnvironmentUV( normal ), kEnvironmentDiffuseLayer, tileSize );

    float level = roughness * float( kEnvironmentSpecularLevels );
    uint lower = uint( floor( level ) );
    uint upper = min( lower + 1u, kEnvironmentSpecularLevels );
    float2 reflectionUV = EnvironmentUV( reflection );
    float3 first = lower == 0u
        ? ReadEnvironment( reflection, 0.0, source )
        : ReadFilteredEnvironment( reflectionUV, lower, tileSize );
    float3 second = ReadFilteredEnvironment( reflectionUV, upper, tileSize );
    float3 filtered = lerp( first, second, frac( level ) );

    float2 brdf = GetEnvironmentBRDF( nDotV, roughness );
    float3 singleScattered = specular * brdf.x + brdf.y;
    float lost = 1.0 - ( brdf.x + brdf.y );
    float3 averageFresnel = specular + ( 1.0 - specular ) * kAverageFresnelWeight;
    float3 multipleScattered = singleScattered * averageFresnel * lost / max( 1.0 - lost * averageFresnel, kEpsilon );
    float3 reflected = singleScattered + multipleScattered;
    return irradiance * albedo * saturate( 1.0 - reflected ) + ( filtered * singleScattered + irradiance * multipleScattered );
}
