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

// What terrain, grass and hair share: the light that arrives from a lamp or the sun, and its shadows.

#pragma once

#include "AreaLighting_Helpers.slang"
#include "Atmosphere_Helpers.slang"
#include "FogShadow.slang"
#include "Lighting_Helpers.slang"
#include "SceneLights.slang"
#include "ShadowLookup.slang"
#include "TerrainSurface_Helpers.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) terrainTextures;
MKT_DECLARE_TEXTURE_SRV( TextureCube<float4> ) terrainEnvironments;
MKT_DECLARE_SAMPLERS terrainSamplers;

struct TerrainShadowMaps : IShadowMaps {
    uint64_t mRecords;

    ShadowMetadata LoadRecord( uint index ) {
        return LoadBufferValue<ShadowMetadata>( mRecords, index * sizeof( ShadowRecord ) + ShadowMetadataOffset );
    }

    float4x4 LoadMatrix( uint index, uint face ) {
        return LoadBufferValue<float4x4>( mRecords, index * sizeof( ShadowRecord ) + face * sizeof( float4x4 ) );
    }

    Texture2D<float4> GetMap( uint texture ) {
        return terrainTextures[NonUniformResourceIndex( texture )];
    }
};

// The drawn triangle's own plane, towards the side of the shading normal: what shadow maps are
// compared along. Rounded grass normals and normal maps describe no plane. Uses derivatives, so call
// it before the lights are walked.
float3 GetReceiverNormal( float3 world, float3 normal ) {
    float3 plane = normalize( cross( ddx( world ), ddy( world ) ) );
    return dot( plane, normal ) < 0.0 ? -plane : plane;
}

// Which of the sun's layers a surface takes.
enum class SunLayer {
    eNone,  // hair, and captures the layers weren't drawn for
    eGround,
    eGrass,
};

// A light's visibility from its shadow maps, or for the sun from the layer worked out for the whole picture. That of
// grass only holds what stands right in front of a blade.
float GetLightShadow( uint64_t records, uint recordCount, LightInfo light, float3 world, float3 receiverNormal, float viewDepth, float3 screenPosition, SunLayer layer ) {
    TerrainShadowMaps maps;
    maps.mRecords = records;
    ShadowMetadata record;
    if ( !FindShadowRecord( maps, light, recordCount, record ) ) {
        return 1.0;
    }

    bool hasLayer = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL && layer != SunLayer::eNone;
    uint texture = hasLayer ? record.TextureID( layer == SunLayer::eGrass ? kGrassLayerSlot : kSunLayerSlot ) : kMissingShadowTexture;
    float seen = 1.0;
    bool isSame = texture != kMissingShadowTexture && LoadSunLayer( maps.GetMap( texture ), screenPosition, seen );
    if ( isSame && layer == SunLayer::eGround ) {
        return seen;
    }

    float visibility = SampleShadow( maps, light, record, world, receiverNormal, viewDepth );
    return isSame ? min( visibility, seen ) : visibility;
}

// What arrives at a point from a light, and from where. An area light counts as one direction,
// towards its middle, with what a surface facing that way would receive: enough for blades and
// strands, which are thinner than any reflection of the light's shape.
struct IncomingLight {
    float3 mDirection;
    float3 mIlluminance;
};

IncomingLight GetIncomingLight( LightInfo light, CameraInfo camera, float3 world ) {
    IncomingLight result;
    result.mIlluminance = light.mDiffuse.rgb * light.mIntensity;

    if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
        result.mDirection = normalize( -light.mDirection.xyz );

        if ( light.mDirection.w > 0.5 && camera.mAtmosphere != 0 ) {
            AtmosphereData atmosphere = LoadBufferValue<AtmosphereData>( camera.mAtmosphere, 0 );
            result.mIlluminance = AtmosSurfaceSun( atmosphere, world, terrainTextures[camera.mAtmosphereTransmittance], terrainSamplers[camera.mAtmosphereSampler] );
        }

        result.mIlluminance *= GetSunTransmittance( camera, world, result.mDirection );
        return result;
    }

    float3 toLight = light.mPosition.xyz - world;
    result.mDirection = AreaSafeDirection( toLight );
    result.mIlluminance *= GetFogTransmittance( camera, world, result.mDirection, length( toLight ), false );

    if ( light.mActiveLightType != LIGHT_TYPE_AREA ) {
        result.mIlluminance *= GetPunctualAttenuation( light, toLight );
        return result;
    }

    result.mIlluminance *= SampleAreaLight( light, world, result.mDirection, result.mDirection, 1.0 ).mIrradiance;

    if ( light.mAreaEmission.x != kInvalidLightTexture ) {
        result.mIlluminance *= AreaDiffuseTexture( light, world, result.mDirection, terrainTextures[NonUniformResourceIndex( light.mAreaEmission.x )],
            terrainSamplers[NonUniformResourceIndex( light.mAreaEmission.y )] );
    }

    return result;
}
