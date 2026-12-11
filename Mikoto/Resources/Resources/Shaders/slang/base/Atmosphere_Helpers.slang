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

// Atmosphere parameterization adapted from Mirinae, Copyright (c) 2023 Sungmin Woo (MIT).
// https://github.com/SausageTaste/mirinae/blob/54293d427b1c107f0566a0db59935950546e1528/LICENSE

// Atmosphere data layout, planet-space conversion and transmittance-LUT coordinates. These
// helpers connect world-space surfaces and rays to the atmosphere integration tables.

#pragma once

static const float AtmosGroundOffset = 0.01;

// Matches the 32x32x32 aerial-perspective atlas allocated by AtmosphereModule.
static const uint kAtmosAerialSliceSize = 32;
static const uint kAtmosAerialSliceCount = 32;
static const uint kAtmosAerialLastSlice = kAtmosAerialSliceCount - 1;
static const uint kAtmosAerialAtlasHeight = kAtmosAerialSliceSize * kAtmosAerialSliceCount;

struct AtmosphereData {
    float4 mRadii;
    float4 mRayleigh;
    float4 mMie;
    float4 mOzone;
    float4 mGround;
    float4 mSunDirection;
    float4 mSunIlluminance;
    float4 mView;
};

// World to the planet-centred atmosphere domain. As in Mirinae, world up is radial at the
// scene origin and the planet is centred one ground radius R_g below it:
//
//   p = ( world - ( 0, h_0, 0 ) ) * scale + ( 0, R_g, 0 )
//
// with h_0 = mRadii.w the world-space ground height and scale = mRadii.z the world-to-atmosphere unit scale.
// https://github.com/SausageTaste/mirinae/blob/54293d427b1c107f0566a0db59935950546e1528/asset/slang/atmos/sky_view.slang#L24-L45
float3 AtmosPlanetPosition( AtmosphereData a, float3 world ) {
    return ( world - float3( 0, a.mRadii.w, 0 ) ) * a.mRadii.z + float3( 0, a.mRadii.x, 0 );
}

// Lift points below the ground sphere onto it (plus a small offset), keeping their direction.
float3 AtmosClampGround( AtmosphereData a, float3 position ) {
    float radius = length( position );
    float minimum = a.mRadii.x + AtmosGroundOffset;
    if ( radius >= minimum ) {
        return position;
    }

    float3 up = radius > 1e-4 ? position / radius : float3( 0, 1, 0 );
    return up * minimum;
}

// Ray / origin-centred sphere intersection, in the numerically stable closest-point form:
//
//   t = -( o.d ) -+ sqrt( r^2 - |o - ( o.d ) d|^2 )
//
// Subtracting the perpendicular distance avoids the cancellation of b^2 - c for far origins.
bool AtmosSphereInterval( float3 origin, float3 direction, float radius, out float2 hits ) {
    float projected = dot( origin, direction );
    float3 closest = origin - projected * direction;
    float discriminant = radius * radius - dot( closest, closest );

    if ( discriminant < 0 ) {
        hits = 0;
        return false;
    }

    float halfChord = sqrt( discriminant );
    hits = -projected + float2( -halfChord, halfChord );
    return true;
}

// Nearest forward intersection. A negative result means the ray misses.
float AtmosSphere( float3 origin, float3 direction, float radius ) {
    float2 hits;
    if ( !AtmosSphereInterval( origin, direction, radius, hits ) || hits.y < 0 ) {
        return -1;
    }

    return hits.x >= 0 ? hits.x : hits.y;
}

// Texel centres span [0, 1] in the mathematical LUT domain: u' = ( u ( N - 1 ) + 0.5 ) / N.
float2 AtmosUnitToTexel( float2 uv, float2 size ) {
    return ( saturate( uv ) * ( size - 1 ) + 0.5 ) / size;
}

// Transmittance-LUT coordinates for radius r and view/sun cosine mu (Bruneton's
// parameterization, used by Hillaire). With ground and top radii R_g, R_t:
//
//   H   = sqrt( R_t^2 - R_g^2 )                         distance to the top along the horizon at the ground
//   rho = sqrt( r^2 - R_g^2 )                           distance to the horizon from r
//   d   = -r mu + sqrt( r^2 ( mu^2 - 1 ) + R_t^2 )      distance to the top of the atmosphere
//   u   = ( d - d_min ) / ( d_max - d_min ),  d_min = R_t - r,  d_max = rho + H
//   v   = rho / H
//
// This gives long horizon paths more resolution. https://sebh.github.io/publications/egsr2020.pdf
float2 AtmosTransmittanceUv( AtmosphereData a, float height, float cosine ) {
    float H = sqrt( max( 0, a.mRadii.y * a.mRadii.y - a.mRadii.x * a.mRadii.x ) );
    float rho = sqrt( max( 0, height * height - a.mRadii.x * a.mRadii.x ) );
    float d = max( 0, -height * cosine +
                              sqrt( max( 0, height * height * ( cosine * cosine - 1 ) + a.mRadii.y * a.mRadii.y ) ) );
    float minimum = a.mRadii.y - height;

    return AtmosUnitToTexel( float2( ( d - minimum ) / max( 1e-4, rho + H - minimum ), rho / H ), float2( 256, 64 ) );
}

// Transmittance from a point to the sun: zero when the planet blocks the sun, one above
// the atmosphere when the sun ray never enters it. Points above the top are moved to
// the atmosphere boundary first, since the LUT only covers r <= R_t.
float3 AtmosSunTransmittance( AtmosphereData a, float3 position, float3 sun, Texture2D<float4> lut, SamplerState lutSampler ) {
    if ( AtmosSphere( position, sun, a.mRadii.x ) >= 0 ) {
        return 0;
    }

    float height = length( position );
    if ( height > a.mRadii.y ) {
        float2 hits;
        if ( !AtmosSphereInterval( position, sun, a.mRadii.y, hits ) || hits.x < 0 ) {
            return 1;
        }

        position += hits.x * sun;
        height = a.mRadii.y;
    }

    float2 uv = AtmosTransmittanceUv( a, height, dot( position / height, sun ) );
    return lut.SampleLevel( lutSampler, uv, 0 ).rgb;
}

// Mirinae evaluates the sunlight's path through air at each surface:
// https://github.com/SausageTaste/mirinae/blob/54293d427b1c107f0566a0db59935950546e1528/asset/slang/compo/atmos_surface.slang#L100-L124
float3 AtmosSurfaceSun( AtmosphereData a, float3 world, Texture2D<float4> lut, SamplerState lutSampler ) {
    float3 position = AtmosClampGround( a, AtmosPlanetPosition( a, world ) );
    return a.mSunIlluminance.xyz * AtmosSunTransmittance( a, position, a.mSunDirection.xyz, lut, lutSampler );
}
