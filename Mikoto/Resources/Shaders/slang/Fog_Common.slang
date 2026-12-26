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

// What the fog's passes share: their frame, and the light a cell of the grid gets from each lamp.

#pragma once

#include "base/AirLight.slang"
#include "base/AmbientLight.slang"
#include "base/AreaLighting_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/FogShadow.slang"
#include "base/LightInfo.slang"
#include "base/Memory_Helpers.slang"
#include "base/PunctualLighting_Helpers.slang"
#include "base/PushConstants.slang"
#include "base/SceneLights.slang"
#include "base/ShadowMap_Helpers.slang"
#include "base/Volume_Helpers.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_SRV( TextureCube<float4> ) cubemaps;
MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) volumes;
MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) volumeOutputs;
MKT_DECLARE_SAMPLERS samplers;

#include "base/MediumLighting_Helpers.slang"

// FogFrame in AirModule.hh. It starts with what everyone else reads of it.
struct FogFrame {
    AirFrame mAir;

    // The last frame, to find what a cell held then.
    float4x4 mPreviousViewProjection;
    float4 mPreviousCamera; // w: 1 for orthographic cameras
    float4 mPreviousForward;// w: where its grid ended
    float mHistoryWeight;
    uint mFrameIndex;
    uint mAnimatesNoise;    // something downstream averages frames
    uint mPadding;
};

// The integral of e^( -k t ) over a step: ( 1 - e^( -k s ) ) / k, and s where k is close to zero.
float3 GetSegmentIntegral( float3 extinction, float step ) {
    float3 depth = extinction * step;
    float3 exact = ( 1.0 - exp( -depth ) ) / max( extinction, 1e-9 );
    return select( depth < 1e-3, step * ( 1.0 - 0.5 * depth ), exact );
}

// The first sun with a shadow map: its shafts are the ones worth sharpening.
bool FindShadowedSun( CameraInfo camera, float3 position, out LightInfo sun ) {
    LightIterator suns = GetSuns( camera );

    while ( GetNextLight( suns, position, sun ) ) {
        if ( sun.mActiveLightType == LIGHT_TYPE_DIRECTIONAL && sun.mShadowIndex >= 0 ) {
            return true;
        }
    }

    return false;
}

/** A light at a point in the air, with nothing in its way yet. */
struct AirIlluminance {
    float3 mIncoming;// towards the light
    float mDistance;
    float3 mValue;
    bool mIsSun;
};

// False where the light doesn't reach.
bool GetAirIlluminance( CameraInfo camera, LightInfo light, float3 position, out AirIlluminance arriving ) {
    arriving.mIsSun = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL;
    float3 toLight = arriving.mIsSun ? -light.mDirection.xyz : light.mPosition.xyz - position;
    arriving.mDistance = arriving.mIsSun ? kSunDistance : length( toLight );
    arriving.mIncoming = float3( 0.0, 1.0, 0.0 );
    arriving.mValue = float3( 0.0 );

    if ( arriving.mDistance <= 1e-6 || dot( toLight, toLight ) <= 1e-12 ) {
        return false;
    }

    arriving.mIncoming = normalize( toLight );
    arriving.mValue = light.mDiffuse.rgb * light.mIntensity;

    if ( arriving.mIsSun ) {
        // The atmosphere's sun is red at dusk, in fog as on walls.
        if ( light.mDirection.w > 0.5 && camera.mAtmosphere != 0 ) {
            arriving.mValue = AtmosSurfaceSun( LoadBufferValue<AtmosphereData>( camera.mAtmosphere, 0 ), position,
                textures[camera.mAtmosphereTransmittance], samplers[camera.mAtmosphereSampler] );
        }
    }
    else if ( light.mActiveLightType == LIGHT_TYPE_AREA ) {
        // One direction stands for the whole light.
        AreaLightSample area = SampleAreaLight( light, position, arriving.mIncoming, arriving.mIncoming, 1.0 );
        arriving.mIncoming = area.mDiffuseDirection;
        arriving.mValue *= area.mIrradiance;
        if ( light.mAreaEmission.x != 0xffffffffu ) {
            arriving.mValue *= AreaDiffuseTexture( light, position, arriving.mIncoming,
                textures[NonUniformResourceIndex( light.mAreaEmission.x )], samplers[NonUniformResourceIndex( light.mAreaEmission.y )] );
        }
    }
    else {
        // Falloff, and the cone for spots ( PunctualLighting_Helpers.slang ).
        arriving.mValue *= GetPunctualAttenuation( light, toLight );
    }

    return any( arriving.mValue > 0.0 );
}

// The sky's light, the same from every direction.
float3 GetSkyMean( uint irradiance, uint sampler ) {
    const float3 directions[kCubemapFaceCount] = { float3( 1, 0, 0 ), float3( -1, 0, 0 ), float3( 0, 1, 0 ),
        float3( 0, -1, 0 ), float3( 0, 0, 1 ), float3( 0, 0, -1 ) };
    float3 sum = float3( 0.0 );

    for ( uint face = 0; face < kCubemapFaceCount; ++face ) {
        sum += cubemaps[irradiance].SampleLevel( samplers[sampler], directions[face], 0.0 ).rgb;
    }

    // The irradiance cube is divided by pi already.
    return sum / float( kCubemapFaceCount );
}
