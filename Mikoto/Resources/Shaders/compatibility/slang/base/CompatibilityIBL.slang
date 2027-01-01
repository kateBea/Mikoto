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
[[vk::binding( 24, 0 )]] Texture3D probeRed : register( t24 );
[[vk::binding( 25, 0 )]] Texture3D probeGreen : register( t25 );
[[vk::binding( 26, 0 )]] Texture3D probeBlue : register( t26 );
[[vk::binding( 27, 0 )]] Texture3D probeSky : register( t27 );
[[vk::binding( 28, 0 )]] Texture3D probeValidity : register( t28 );
[[vk::binding( 29, 0 )]] Texture3D probeIndex : register( t29 );

struct FixedProbeTextures : IProbeVolumeTextures {
    float4 LoadBrick( uint3 brick ) {
        return probeIndex.Load( int4( brick, 0 ) );
    }

    float4 Sample( uint kind, float3 uvw ) {
        switch ( kind ) {
            case 0:
                return probeRed.SampleLevel( environmentSampler, uvw, 0.0 );
            case 1:
                return probeGreen.SampleLevel( environmentSampler, uvw, 0.0 );
            case 2:
                return probeBlue.SampleLevel( environmentSampler, uvw, 0.0 );
            case kProbeSky:
                return probeSky.SampleLevel( environmentSampler, uvw, 0.0 );
            default:
                return probeValidity.SampleLevel( environmentSampler, uvw, 0.0 );
        }
    }
};

/** The light around a point, divided by pi, where @p sky is what an open sky would give. */
float3 GetAmbientLight( float3 position, float3 normal, float3 sky ) {
    if ( frame.Probes.mBricks.x == 0.0 ) {
        return sky;
    }

    FixedProbeTextures textures;
    float4 baked = SampleProbeVolume( textures, frame.Probes, position, normal, sky );
    return lerp( sky, baked.rgb, baked.w );
}

// The hemispherical average of Schlick's Fresnel is F0 + ( 1 - F0 ) / 21.
static const float kAverageFresnelWeight = 1.0 / 21.0;

float3 ReadFilteredEnvironment( float2 uv, uint layer, uint2 tileSize ) {
    uint stride = tileSize.y + 2u * kEnvironmentGutter;
    uint2 extent = uint2( tileSize.x + 2u * kEnvironmentGutter, stride * ( kEnvironmentSpecularLevels + 1u ) );
    float2 origin = float2( kEnvironmentGutter, layer * stride + kEnvironmentGutter );
    return environmentAtlas.SampleLevel( environmentSampler, ( origin + uv * float2( tileSize ) ) / float2( extent ), 0.0 ).rgb;
}

// What a mirror shows. Phones have 16 textures in a stage, too few for six faces beside the material and the probes:
// there a sky made of faces is a little blurred in mirrors.
float3 ReadMirroredEnvironment( float3 reflection, float2 uv, uint2 tileSize, float source ) {
#if defined( MKT_SUPPORT_OPENGLES )
    return source == kCubeFacesEnvironment ? ReadFilteredEnvironment( uv, 1u, tileSize ) : ReadPanorama( reflection, 0.0, source );
#else
    return ReadEnvironment( reflection, 0.0, source );
#endif
}

// The split-sum table's scale and bias ( A, B ): a white GGX lobe reflects E( mu, roughness ) = A + B of
// the light, and F0 A + B for normal reflectance F0.
// https://cdn2.unrealengine.com/Resources/files/2013SiggraphPresentationsNotes-26915738.pdf
float2 GetEnvironmentBRDF( float nDotV, float roughness ) {
    float2 lutUV = float2( nDotV, 1.0 - roughness );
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
float3 GetCompatibilityIBL( float3 position, float3 normal, float3 reflection, float nDotV, float roughness,
    float3 albedo, float3 specular, float source ) {
    uint width, height;
    environmentAtlas.GetDimensions( width, height );
    uint2 tileSize = uint2( width, height / ( kEnvironmentSpecularLevels + 1u ) ) - 2u * kEnvironmentGutter;
    // The caller applies the sky's strength to everything, so what was baked has to come without it.
    float3 sky = ReadFilteredEnvironment( EnvironmentUV( normal ), kEnvironmentDiffuseLayer, tileSize );
    float strength = max( frame.Environment.x, kEpsilon );
    float3 irradiance = GetAmbientLight( position, normal, sky * strength ) / strength;
    // A closed room must not mirror the sky.
    float skyScale = saturate( dot( irradiance, float3( 1.0 ) ) / max( dot( sky, float3( 1.0 ) ), kEpsilon ) );

    float level = roughness * float( kEnvironmentSpecularLevels );
    uint lower = uint( floor( level ) );
    uint upper = min( lower + 1u, kEnvironmentSpecularLevels );
    float2 reflectionUV = EnvironmentUV( reflection );
    float3 first = lower == 0u
        ? ReadMirroredEnvironment( reflection, reflectionUV, tileSize, source )
        : ReadFilteredEnvironment( reflectionUV, lower, tileSize );
    float3 second = ReadFilteredEnvironment( reflectionUV, upper, tileSize );
    float3 filtered = lerp( first, second, frac( level ) ) * ( frame.Probes.mBricks.x == 0.0 ? 1.0 : skyScale );

    float2 brdf = GetEnvironmentBRDF( nDotV, roughness );
    float3 singleScattered = specular * brdf.x + brdf.y;
    float lost = 1.0 - ( brdf.x + brdf.y );
    float3 averageFresnel = specular + ( 1.0 - specular ) * kAverageFresnelWeight;
    float3 multipleScattered = singleScattered * averageFresnel * lost / max( 1.0 - lost * averageFresnel, kEpsilon );
    float3 reflected = singleScattered + multipleScattered;
    return irradiance * albedo * saturate( 1.0 - reflected ) + ( filtered * singleScattered + irradiance * multipleScattered );
}
