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

#include "CompatibilityFrame.slang"


static const float kEpsilon = 0.0001;
static const float kMinimumRoughness = 0.04;
static const float kGrazingReflectanceScale = 25.0;
static const float kPi = 3.14159265358979;

// The way to a light, and what is left of it there: distance, range and cone.
float GetLightAttenuation( Light light, float3 position, out float3 incoming ) {
    incoming = -light.DirectionRadius.xyz;
    if ( light.PositionType.w <= 0.0 ) {
        return 1.0;
    }

    float3 offset = light.PositionType.xyz - position;
    float distanceSquared = max( dot( offset, offset ), kEpsilon );
    float radius = max( light.DirectionRadius.w, kEpsilon );
    float relativeDistance = distanceSquared / ( radius * radius );
    float fade = saturate( 1.0 - relativeDistance * relativeDistance );

    incoming = offset * rsqrt( distanceSquared );
    float attenuation = fade * fade / distanceSquared;

    // The cone, squared as in KHR_lights_punctual ( PunctualLighting_Helpers.slang ).
    if ( light.PositionType.w == 2.0 ) {
        float cone = saturate( ( dot( -incoming, light.DirectionRadius.xyz ) - light.Spot.y ) / max( light.Spot.x - light.Spot.y, kEpsilon ) );
        attenuation *= cone * cone;
    }

    return attenuation;
}

// energyCompensation scales the specular lobe for the light single scattering loses ( GetEnergyCompensation ).
float3 DirectLight( Light light, float3 position, float3 normal, float3 view, float3 diffuse, float3 specular,
    float metallic, float roughness, float3 energyCompensation = float3( 1.0 ) ) {
    float3 incoming;
    float attenuation = GetLightAttenuation( light, position, incoming );

    float nDotL = saturate( dot( normal, incoming ) );
    if ( nDotL == 0.0 ) {
        return 0.0;
    }

    // GGX with height-correlated Smith visibility and Schlick's Fresnel over a Lambertian body that
    // keeps what the interface lets through:
    //
    //   f = ( 1 - F ) diffuse / pi + F D V,   D = a^2 / ( pi ( ( n.h )^2 ( a^2 - 1 ) + 1 )^2 )
    //   V = 0.5 / ( n.l sqrt( n.v^2 ( 1 - a^2 ) + a^2 ) + n.v sqrt( n.l^2 ( 1 - a^2 ) + a^2 ) )
    //
    // F90 falls to zero under 2% reflectance, so a black surface has no rim.
    float3 sum = incoming + view;
    float3 halfVector = sum * rsqrt( max( dot( sum, sum ), kEpsilon ) );
    float nDotV = max( abs( dot( normal, view ) ), kEpsilon );
    float nDotH = saturate( dot( normal, halfVector ) );
    float vDotH = saturate( dot( view, halfVector ) );
    float reflectance90 = saturate( max( max( specular.r, specular.g ), specular.b ) * kGrazingReflectanceScale );

    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;
    float denominator = nDotH * nDotH * ( alpha2 - 1.0 ) + 1.0;
    float distribution = alpha2 / max( kPi * denominator * denominator, kEpsilon );
    float visibility = 0.5 / max( nDotL * sqrt( nDotV * nDotV * ( 1.0 - alpha2 ) + alpha2 ) +
                                  nDotV * sqrt( nDotL * nDotL * ( 1.0 - alpha2 ) + alpha2 ), kEpsilon );
    float3 fresnel = specular + ( reflectance90 - specular ) * pow( 1.0 - vDotH, 5.0 );
    float3 diffuseBRDF = ( 1.0 - fresnel ) * diffuse / kPi;
    float3 specularBRDF = fresnel * distribution * visibility * energyCompensation;
    return ( diffuseBRDF + specularBRDF ) * light.Radiance.rgb * ( attenuation * nDotL );
}
