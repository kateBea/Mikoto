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

// Blend terrain material layers using paint weights and height/triplanar mapping. Evaluate
// sun/ambient lighting and compose atmospheric media over the resulting surface.

#include "base/PunctualLighting_Helpers.slang"
#include "base/Atmosphere_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/Clouds_Shadow.slang"
#include "base/Lighting_Helpers.slang"
#include "base/ShadowMap_Helpers.slang"
#include "base/TerrainLighting_Helpers.slang"
#include "base/TerrainMaterial_Helpers.slang"
#include "base/TerrainRender_Helpers.slang"
#include "base/TerrainSurface_Helpers.slang"
#include "base/TerrainVirtual_Helpers.slang"
#include "base/HairOpacityShadow_Helpers.slang"
#include "base/WaterRefractionFrame_Helpers.slang"
#include "base/Decal_Helpers.slang"
#include "base/DecalBuffer_Helpers.slang"
#include "base/ReflectionProbe_Helpers.slang"

// Decal textures come from the same heap as the layers.
struct TerrainDecalTextures : IDecalTextures {
    float4 SampleGrad( uint texture, uint sampler, float2 uv, float2 dx, float2 dy ) {
        return terrainTextures[NonUniformResourceIndex( texture )].SampleGrad( terrainSamplers[NonUniformResourceIndex( sampler )], uv, dx, dy );
    }
};

// Reflection probe cubes come from the same heap as the sky's.
struct TerrainProbeCubes : IReflectionProbeCubes {
    SamplerState mSampler;

    float3 SampleCube( uint cube, float3 direction, float lod ) {
        return terrainEnvironments[NonUniformResourceIndex( cube )].SampleLevel( mSampler, direction, lod ).rgb;
    }
};

// Layer textures come from the terrain heap; implicit derivatives choose mip levels.
struct TerrainFragmentSampler : ITerrainTextureSampler {
    uint mSampler;

    float4 Sample( uint texture, float2 coordinates, float2 dx, float2 dy ) {
        return terrainTextures[NonUniformResourceIndex( texture )].Sample( terrainSamplers[mSampler], coordinates );
    }
};

[shader( "fragment" )]
float4 main( float height : TEXCOORD0, float2 grid : TEXCOORD1, float3 world : TEXCOORD2, float3 normal : TEXCOORD3, float2 uv : TEXCOORD4, float4 position : SV_Position ) : SV_Target0 {
    bool waterRefraction = ( parameters.mDebugFlags & kTerrainWaterRefractionPass ) != 0;
    if ( waterRefraction ) {
        // This capture reuses the palette address slot for its frame record.
        float4 plane = LoadBufferValue<float4>( parameters.mElevationColors.address, 0 );
        ClipWaterRefraction( world, plane );
    }
    if ( IsTerrainOpen( GetDrawnTerrain(), uv ) ) {
        discard;
    }

    TerrainSurfaceData surface = LoadBufferValue<TerrainSurfaceData>( parameters.mSurface, 0 );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float3 n = normalize( normal );
    float3 v = normalize( camera.mViewPosition.xyz - world );
    SamplerState layerSampler = terrainSamplers[surface.mControls.x];
    float2 uvDx = ddx( uv );
    float2 uvDy = ddy( uv );

    // Landscapes with a virtual texture read their baked layers ( base/TerrainVirtual_Helpers ); until
    // a page within kTerrainVirtualMaxFallbackMips of the wanted one is resident, and in water
    // refraction captures, the layers are evaluated here.
    TerrainLayerShading layers;
    TerrainVirtualPage page;
    TerrainVirtualRecord record;
    bool baked = false;

    if ( !waterRefraction && surface.mVirtualTexture != 0 ) {
        record = LoadBufferValue<TerrainVirtualRecord>( surface.mVirtualTexture, 0 );
        baked = FindTerrainVirtualPage( record, uv, uvDx, uvDy, uint2( position.xy ), true, page ) &&
            page.mCoarser <= kTerrainVirtualMaxFallbackMips;
    }

    if ( baked ) {
        float4 albedoRoughness;
        SampleTerrainVirtual( terrainTextures[NonUniformResourceIndex( record.mAlbedo )], terrainTextures[NonUniformResourceIndex( record.mNormal )],
            terrainSamplers[record.mSampler], record, page, uvDx, uvDy, albedoRoughness, layers.mNormal );

        layers.mAlbedo = albedoRoughness.rgb * albedoRoughness.rgb;
        layers.mRoughness = albedoRoughness.a;
    }
    else {
        TerrainFragmentSampler layerTextures = { surface.mControls.x };
        layers = EvaluateTerrainLayers( layerTextures, surface, world, float3( 0 ), float3( 0 ), n, uv, height );
    }

    float3 albedo = layers.mAlbedo;
    float roughness = layers.mRoughness;
    n = layers.mNormal;
    MaterialGraphInputs graphInput = GetMaterialGraphInputs( uv, world, normalize( normal ), float4( albedo, 1 ) );
    graphInput.mUvDx = uvDx;
    graphInput.mUvDy = uvDy;
    graphInput.mPositionDx = ddx( world );
    graphInput.mPositionDy = ddy( world );
    SetMaterialGraphTangentFrame( graphInput, graphInput.mUvDx, graphInput.mUvDy,
        graphInput.mPositionDx, graphInput.mPositionDy );
    MaterialGraphResult graph = EvaluateMaterialGraph( surface.mGraph, graphInput, layerSampler );
    static const float kTerrainOpacityCutoff = .5;
    if ( ( surface.mGraph.mConnectedMask & GraphOpacity ) != 0 && graph.mColorOpacity.a < kTerrainOpacityCutoff ) {
        discard;
    }
    if ( ( graph.mMask & GraphColor ) != 0 ) {
        albedo = graph.mColorOpacity.rgb;
    }
    if ( ( graph.mMask & GraphRoughness ) != 0 ) {
        roughness = graph.mSurface.y;
    }
    if ( ( graph.mMask & GraphNormal ) != 0 ) {
        n = normalize( graph.mNormal.xyz );
    }
    float metallic = ( graph.mMask & GraphMetallic ) != 0 ? saturate( graph.mSurface.x ) : 0;
    ApplyFarGrass( surface, GetFarGrassShare( surface, length( camera.mViewPosition.xyz - world ) ), world, normalize( normal ), uv, height, albedo, roughness, n );

    // Decals on the ground ( base/Decal_Helpers ), on the terrain's decal layers and channels: road
    // markings, tracks, puddles. Water refraction captures take none.
    DecalSurface decals = MakeDecalSurface( albedo, roughness, metallic, n );
    if ( !waterRefraction ) {
        TerrainDecalTextures decalTextures;
        DecalReceiver receiver;
        receiver.mPosition = world;
        receiver.mPositionDx = ddx( world );
        receiver.mPositionDy = ddy( world );
        receiver.mGeometricNormal = normalize( normal );
        receiver.mViewPosition = camera.mViewPosition.xyz;
        receiver.mLayers = GetTerrainDecalLayers( surface );
        receiver.mTransparent = false;

        float3 viewPosition = mul( camera.mViewMatrix, float4( world, 1.0 ) ).xyz;
        uint channels = GetTerrainDecalChannels( surface );
        ApplyDecalBuffer( camera.mDecals, position.xy, channels, decals );
        ApplyClusteredDecals( decalTextures, camera.mDecals, viewPosition, position, camera.mPlanes.xy, camera.mScreenDimensions.xy,
            receiver, channels, decals );

        albedo = decals.mBaseColor;
        roughness = decals.mRoughness;
        metallic = decals.mMetallic;
        n = decals.mNormal;
    }

    float3 f0 = lerp( float3( .04 ), albedo, metallic );
    roughness = clamp( roughness, .04, 1 );
    // Path tracing presents this legacy terrain overlay after tone mapping;
    // it must not load the raster renderer's absent lighting buffers.
    float3 color = surface.mLighting.w > .5 ? albedo : 0;
    if ( ( graph.mMask & GraphEmissionColor ) != 0 ) {
        color += graph.mEmission.rgb * graph.mSurface.z;
    }
    color += decals.mEmission;
    float viewDepth = -mul( camera.mViewMatrix, float4( world, 1 ) ).z;
    for ( uint index = 0; index < uint( surface.mLighting.x ); ++index ) {
        LightInfo light = LoadBufferValue<LightInfo>( surface.mLightBuffer, index * sizeof( LightInfo ) );
        if ( light.mActiveLightType == LIGHT_TYPE_INACTIVE || light.mActiveLightType == LIGHT_TYPE_AREA ) {
            continue;
        }
        float3 delta = light.mPosition.xyz - world;
        float distance = max( length( delta ), .001 );
        float3 l = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? normalize( -light.mDirection.xyz ) : delta / distance;
        // Color × intensity in shader units, with the point/spot falloff ( PunctualLighting_Helpers.slang ).
        float attenuation = light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ? 1 : GetPunctualAttenuation( light, delta );
        float3 incoming = light.mDiffuse.rgb * light.mIntensity * attenuation;
        if ( light.mDirection.w > .5 && camera.mAtmosphere != 0 ) {
            AtmosphereData atmosphere = LoadBufferValue<AtmosphereData>( camera.mAtmosphere, 0 );
            incoming = AtmosSurfaceSun( atmosphere, world, terrainTextures[camera.mAtmosphereTransmittance], terrainSamplers[camera.mAtmosphereSampler] );
        }
        if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
            incoming *= CloudSurfaceShadow( camera.mClouds, world, l );
        }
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
        float shadow = TerrainSunShadow( surface, light, world, n, viewDepth, position.xyz, false, !waterRefraction );

        // Hair over the ground lets part of the sun through ( base/HairOpacityShadow_Helpers ).
        if ( !waterRefraction && camera.mHairShadow != 0 && light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
            HairOpacityRecord hair = LoadBufferValue<HairOpacityRecord>( camera.mHairShadow, 0 );
            HairOpacityLookup lookup;

            if ( int( hair.mRecord ) == light.mShadowIndex && FindHairOpacity( hair, world, viewDepth, lookup ) ) {
                shadow *= ResolveHairOpacity( lookup,
                    terrainTextures[NonUniformResourceIndex( GetHairOpacityTexture( hair.mOpticalDepth, lookup.mCascade ) )],
                    terrainTextures[NonUniformResourceIndex( GetHairOpacityTexture( hair.mDepth, lookup.mCascade ) )] );
            }
        }

        color += brdf * incoming * nl * shadow;
    }
    if ( surface.mEnvironment.x != 0xffffffffu ) {
        SamplerState environmentSampler = terrainSamplers[surface.mEnvironment.z];
        float3 irradiance = terrainEnvironments[surface.mEnvironment.x].SampleLevel( environmentSampler, n, 0 ).rgb;
        // The reflection probes around the ground take their share first, the sky the rest.
        float3 ray = reflect( -v, n );
        TerrainProbeCubes cubes = { environmentSampler };
        float remaining;
        ReflectionProbeSet probes = {};

        if ( !waterRefraction ) {
            probes = GetPixelReflectionProbes( camera, mul( camera.mViewMatrix, float4( world, 1 ) ).xyz, position );
        }

        float3 reflected = EvaluateReflectionProbes( cubes, probes, world, ray, roughness, remaining );

        if ( remaining > kReflectionProbeMinWeight ) {
            reflected += remaining * terrainEnvironments[surface.mEnvironment.y].SampleLevel( environmentSampler, ray, roughness * surface.mEnvironment.w ).rgb;
        }
        color += surface.mLighting.y * decals.mOcclusion * ( albedo * irradiance / 3.14159265 + reflected * f0 );
    }
    if ( !waterRefraction && surface.mOptions.w > .5 ) {
        TerrainElevationColors palette = parameters.mElevationColors[0];
        color = height < .5 ? lerp( palette.mLow.rgb, palette.mMiddle.rgb, saturate( height * 2 ) ) : lerp( palette.mMiddle.rgb, palette.mHigh.rgb, saturate( height * 2 - 1 ) );
    }
    // Like the water debug view, draw cell edges and vertex dots in pixel units.
    // Both are part of the depth-tested terrain surface; hidden vertices stay hidden.
    const float3 debugColor = float3( 0.0f, 1.0f, 0.0f );
    float2 derivative = max( fwidth( grid ), 1e-5f );
    float2 distance = abs( grid - round( grid ) ) / derivative;
    float visibility = 1.0f - smoothstep( 0.5f, 1.5f, max( derivative.x, derivative.y ) );

    if ( IsDebugView( TerrainDebugFlag::eGridLines ) ) {
        float line = 1.0f - smoothstep( 0.4f, 1.2f, min( distance.x, distance.y ) );
        color = lerp( color, debugColor, line * visibility );
    }

    if ( IsDebugView( TerrainDebugFlag::eVertices ) ) {
        float point = 1.0f - smoothstep( 1.8f, 2.8f, length( distance ) );
        color = lerp( color, debugColor, point * visibility );
    }

    return float4( max( color, 0 ), 1 );
}
