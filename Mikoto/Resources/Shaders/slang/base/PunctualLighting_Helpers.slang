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

#include "LightInfo.slang"
#include "Memory_Helpers.slang"

// Light units ( Graphics/Core/LightUnits.hh ). The editor and files use photometric units: directional
// lights in lux, point and spot lights in lumens, area lights in nits ( cd/m² ). The CPU converts them
// for LightInfo.mIntensity and multiplies by kPhotometricScale ( 1e-4 ), so a 100,000 lx sun arrives
// as 10 and daylight fits FP16 targets. Every light then shades with color × mIntensity:
//
//   directional  E = mIntensity cos θ                         ( scaled illuminance )
//   point, spot  E = mIntensity window( d ) / d² cos θ         ( scaled luminous intensity: I = Φ / 4π for
//                    × cone for spots                             points, I = Φ / Ω for spots, with
//                                                                 Ω = 2π( 1 − cos θ_outer ) their cone,
//                                                                 so a narrower spot is brighter )
//   area         E = mIntensity × the shape's form factor      ( scaled luminance )

// Squared cosine-space falloff from KHR_lights_punctual. Share this between
// surfaces, volumes and traced lights so a cone keeps the same profile in each.
// https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_lights_punctual#inner-and-outer-cone-angles
static const float MinimumSpotCosineWidth = 0.001;

// a = saturate( ( cos - cos_outer ) / ( cos_inner - cos_outer ) )^2
float GetSpotConeAttenuation( float cosine, float innerCosine, float outerCosine ) {
    // The editor and legacy scenes also allow equal angles for a hard edge.
    if ( innerCosine <= outerCosine ) {
        return cosine >= outerCosine ? 1.0 : 0.0;
    }

    float scale = 1.0 / max( MinimumSpotCosineWidth, innerCosine - outerCosine );
    float attenuation = saturate( ( cosine - outerCosine ) * scale );

    return attenuation * attenuation;
}

// Closest distance the inverse-square falloff takes ( 1 cm ): bounds the response at the light itself.
static const float kMinimumPunctualDistanceSquared = 0.0001;

// Point and spot falloff ( Karis 2013; Lagarde, Moving Frostbite to PBR ): inverse square, windowed
// to zero at the light's radius r so its influence ends there without a hard edge.
//   attenuation = saturate( 1 - ( d / r )^4 )^2 / max( d², d_min² )
// https://www.ea.com/frostbite/news/moving-frostbite-to-pb
float GetPunctualDistanceAttenuation( float distanceSquared, float radius ) {
    float ratio = distanceSquared / max( radius * radius, 1e-8 );
    float window = saturate( 1.0 - ratio * ratio );
    return window * window / max( distanceSquared, kMinimumPunctualDistanceSquared );
}

// The falloff toward a point ( toLight = light position - point ), and the cone for spots.
// LightInfo.mAreaEmission on a point or spot light with an IES profile ( PrepassModule ): the texture
// with all profiles, its sampler, this number, and the profile's slice.
static const uint kLightProfileIes = 2;
static const uint kInvalidLightTexture = 0xffffffffu;
static const float kIesPi = 3.14159265358979;

// The compatibility renderer binds no bindless texture arrays: its shaders define
// MKT_LIGHTS_WITHOUT_IES, and the profile factor is one there.
#if !defined( MKT_LIGHTS_WITHOUT_IES )
MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) iesProfiles;
MKT_DECLARE_SAMPLERS iesProfileSamplers;
#endif

// An IES profile ( graphics::IesProfile ): the luminaire's intensity relative to its mean over the
// sphere, so the light keeps its lumens. The vertical angle θ is measured from the nadir axis
// ( mAreaAxisY ), the horizontal angle φ from mAreaAxisX towards nadir × x, and the table's texel
// centres map them as u = φ / 2π, v = θ / π.
float GetIesProfileFactor( LightInfo light, float3 fromLight ) {
#if defined( MKT_LIGHTS_WITHOUT_IES )
    return 1.0;
#else
    if ( light.mAreaEmission.z != kLightProfileIes || light.mAreaEmission.x == kInvalidLightTexture ) {
        return 1.0;
    }

    float3 nadir = light.mAreaAxisY.xyz;
    float3 tangent = light.mAreaAxisX.xyz;
    float3 bitangent = cross( nadir, tangent );
    float theta = acos( clamp( dot( fromLight, nadir ), -1.0, 1.0 ) );
    float phi = atan2( dot( fromLight, bitangent ), dot( fromLight, tangent ) );

    // The middle of a slice, so that its neighbours don't show.
    Texture3D<float4> profiles = iesProfiles[NonUniformResourceIndex( light.mAreaEmission.x )];
    uint3 size;
    profiles.GetDimensions( size.x, size.y, size.z );
    float3 place = float3( frac( phi / ( 2.0 * kIesPi ) ), theta / kIesPi, ( float( light.mAreaEmission.w ) + 0.5 ) / float( size.z ) );
    return profiles.SampleLevel( iesProfileSamplers[light.mAreaEmission.y], place, 0 ).r;
#endif
}

float GetPunctualAttenuation( LightInfo light, float3 toLight ) {
    float distanceSquared = dot( toLight, toLight );
    float attenuation = GetPunctualDistanceAttenuation( distanceSquared, light.mRadius );
    float3 incoming = toLight * rsqrt( max( distanceSquared, 1e-12 ) );

    if ( light.mActiveLightType == LIGHT_TYPE_SPOT ) {
        attenuation *= GetSpotConeAttenuation( dot( normalize( -light.mDirection.xyz ), incoming ), light.mCutOff, light.mOuterCutOff );
    }

    return attenuation * GetIesProfileFactor( light, -incoming );
}

// Match the exact zero-support regions of the surface point/spot attenuation.
// Cluster bounds are conservative; reject these pixels before BRDF and shadow work,
// including when a dense cluster contains many lights whose bounds overlap its AABB.
bool IsPunctualLightContributing( LightReach light, float3 worldPosition ) {
    if ( light.mActiveLightType != LIGHT_TYPE_POINT && light.mActiveLightType != LIGHT_TYPE_SPOT ) {
        return true;
    }

    float3 toLight = light.mPosition.xyz - worldPosition;
    float distanceSquared = dot( toLight, toLight );
    if ( distanceSquared >= light.mRadius * light.mRadius ) {
        return false;
    }

    if ( light.mActiveLightType == LIGHT_TYPE_SPOT ) {
        float3 incoming = toLight / max( sqrt( distanceSquared ), 1e-5 );
        float cosine = dot( normalize( -light.mDirection.xyz ), incoming );
        return GetSpotConeAttenuation( cosine, light.mCutOff, light.mOuterCutOff ) > 0.0;
    }

    return true;
}

bool IsPunctualLightContributing( LightInfo light, float3 worldPosition ) {
    return IsPunctualLightContributing( GetLightReach( light ), worldPosition );
}
