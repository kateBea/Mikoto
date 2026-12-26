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

// Lights the ground while it is drawn: the Forward path, and water's refraction captures.

#include "base/AmbientLight.slang"
#include "base/PunctualLighting_Helpers.slang"
#include "base/Atmosphere_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/Clouds_Shadow.slang"
#include "base/Lighting_Helpers.slang"
#include "base/ShadowMap_Helpers.slang"
#include "base/TerrainLighting_Helpers.slang"
#include "base/TerrainPoint.slang"
#include "base/HairOpacityShadow_Helpers.slang"
#include "base/WaterRefractionFrame_Helpers.slang"
#include "base/ReflectionProbe_Helpers.slang"

// Reflection probe cubes come from the same heap as the sky's.
struct TerrainProbeCubes : IReflectionProbeCubes {
    SamplerState mSampler;

    float3 SampleCube( uint cube, float3 direction, float lod ) {
        return terrainEnvironments[NonUniformResourceIndex( cube )].SampleLevel( mSampler, direction, lod ).rgb;
    }
};

// A lamp with a size: a representative point per lobe ( base/AreaLighting_Helpers ), as on meshes.
float3 EvaluateTerrainAreaLight( LightInfo light, float3 world, float3 n, float3 v, float3 diffuse, float3 f0, float roughness ) {
    AreaSurfaceLighting area = EvaluateAreaLight( light, world, n, v, diffuse, f0, float3( 1.0 ), roughness );

    if ( light.mAreaEmission.x != kInvalidLightTexture ) {
        Texture2D source = terrainTextures[NonUniformResourceIndex( light.mAreaEmission.x )];
        SamplerState sourceSampler = terrainSamplers[NonUniformResourceIndex( light.mAreaEmission.y )];
        area.mDiffuse *= AreaDiffuseTexture( light, world, n, source, sourceSampler );
        area.mSpecular *= AreaSpecularTexture( light, area, roughness, source, sourceSampler );
    }

    return light.mDiffuse.rgb * light.mIntensity * ( area.mDiffuse + area.mSpecular );
}

[shader( "fragment" )]
float4 main( float height : TEXCOORD0, float2 grid : TEXCOORD1, float3 world : TEXCOORD2, float3 normal : TEXCOORD3, float2 uv : TEXCOORD4, float4 position : SV_Position ) : SV_Target0 {
    bool waterRefraction = ( parameters.mDebugFlags & kTerrainWaterRefractionPass ) != 0;
    if ( waterRefraction ) {
        // This capture reuses the palette address slot for its frame record.
        float4 plane = LoadBufferValue<float4>( parameters.mElevationColors.address, 0 );
        ClipWaterRefraction( world, plane );
    }

    TerrainSurfaceData surface = LoadBufferValue<TerrainSurfaceData>( parameters.mSurface, 0 );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    TerrainPoint point = EvaluateTerrainPoint( height, world, normal, uv, position, camera, surface, waterRefraction );
    float3 albedo = point.mAlbedo;
    float roughness = point.mRoughness;
    float metallic = point.mMetalness;
    float3 n = point.mNormal;
    float3 v = normalize( camera.mViewPosition.xyz - world );
    float3 viewPosition = point.mViewPosition;

    float3 f0 = lerp( float3( .04 ), albedo, metallic );
    // Path tracing presents this legacy terrain overlay after tone mapping;
    // it must not load the raster renderer's absent lighting buffers.
    float3 color = ( surface.mLighting.w > .5 ? albedo : 0 ) + point.mEmission;
    float3 receiverNormal = GetReceiverNormal( world, n );
    GrassContact contact = waterRefraction ? GrassContact::eNone : GrassContact::eGround;
    LightIterator lights = ( LightIterator )0;
    if ( surface.mLighting.w < .5 ) {
        // The capture under water sees hidden ground and more than the view, which the grid doesn't cover.
        lights = waterRefraction ? GetAllLights( camera ) : GetLights( camera, viewPosition, position );
    }

    LightInfo light;
    while ( GetNextLight( lights, world, light ) ) {
        if ( light.mActiveLightType == LIGHT_TYPE_AREA ) {
            color += EvaluateTerrainAreaLight( light, world, n, v, albedo * ( 1 - metallic ), f0, roughness );
            continue;
        }

        IncomingLight arriving = GetIncomingLight( light, camera, world );
        float3 l = arriving.mDirection;
        float3 h = normalize( v + l );
        float nl = saturate( dot( n, l ) );
        float nv = max( saturate( dot( n, v ) ), .001 );
        float nh = saturate( dot( n, h ) );
        float vh = saturate( dot( v, h ) );
        float a2 = pow( roughness, 4 );
        float denominator = nh * nh * ( a2 - 1 ) + 1;
        float distribution = a2 / max( 3.14159265 * denominator * denominator, 1e-6 );
        float k = pow( roughness + 1, 2 ) / 8;
        float visibility = ( nl / ( nl * ( 1 - k ) + k ) ) * ( nv / ( nv * ( 1 - k ) + k ) );
        float3 fresnel = f0 + ( 1 - f0 ) * pow( 1 - vh, 5 );
        float3 brdf = albedo * ( 1 - fresnel ) * ( 1 - metallic ) / 3.14159265 + distribution * visibility * fresnel / max( 4 * nl * nv, 1e-5 );
        float shadow = GetLightShadow( surface.mShadowBuffer, uint( surface.mLighting.z ), light, world, receiverNormal, -viewPosition.z, position.xyz, contact );

        // Hair over the ground lets part of the sun through ( base/HairOpacityShadow_Helpers ).
        if ( !waterRefraction ) {
            TerrainShadowMaps maps;
            maps.mRecords = surface.mShadowBuffer;
            shadow *= SampleHairShadow( maps, camera.mHairShadow, light, world, -viewPosition.z );
        }

        color += brdf * arriving.mIlluminance * nl * shadow;
    }
    if ( surface.mEnvironment.x != 0xffffffffu ) {
        SamplerState environmentSampler = terrainSamplers[surface.mEnvironment.z];
        float3 sky = terrainEnvironments[surface.mEnvironment.x].SampleLevel( environmentSampler, n, 0 ).rgb * surface.mLighting.y;
        float3 ambient = GetAmbientLight( camera.mAmbientLight, world, n, sky );
        // The reflection probes around the ground take their share first, the sky the rest.
        float3 ray = reflect( -v, n );
        TerrainProbeCubes cubes = { environmentSampler };
        float remaining;
        ReflectionProbeSet probes = {};

        if ( !waterRefraction ) {
            probes = GetPixelReflectionProbes( camera, viewPosition, position );
        }

        float3 reflected = EvaluateReflectionProbes( cubes, probes, world, ray, roughness, remaining );

        if ( remaining > kReflectionProbeMinWeight ) {
            reflected += remaining * GetAmbientReflectionScale( camera.mAmbientLight, ambient, sky ) * terrainEnvironments[surface.mEnvironment.y].SampleLevel( environmentSampler, ray, roughness * surface.mEnvironment.w ).rgb;
        }
        color += point.mOcclusion * ( albedo * ambient + surface.mLighting.y * reflected * f0 );
    }

    float4 shown = GetTerrainDebugColor( height, grid, !waterRefraction && surface.mOptions.w > .5 );
    color = color * ( 1.0 - shown.a ) + shown.rgb;
    return float4( max( color, 0 ), 1 );
}
