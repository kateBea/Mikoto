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

// What the ground is like at a pixel: paint weights and height blend the layers, or their baked pages
// ( base/TerrainVirtual_Helpers ), then the material's graph, grass far away and decals. The passes that
// light it themselves ( TerrainPlane_Frag ) and the deferred path ( TerrainSurface_Frag ) share it.

#pragma once

#include "Camera_Helpers.slang"
#include "MaterialGraphView.slang"
#include "Decal_Helpers.slang"
#include "DecalBuffer_Helpers.slang"
#include "Lighting_Helpers.slang"
#include "TerrainLighting_Helpers.slang"
#include "TerrainMaterial_Helpers.slang"
#include "TerrainRender_Helpers.slang"
#include "TerrainSurface_Helpers.slang"
#include "TerrainVirtual_Helpers.slang"
#include "Weather.slang"

// Decal textures come from the same heap as the layers.
struct TerrainDecalTextures : IDecalTextures {
    float4 SampleGrad( uint texture, uint sampler, float2 uv, float2 dx, float2 dy ) {
        return terrainTextures[NonUniformResourceIndex( texture )].SampleGrad( terrainSamplers[NonUniformResourceIndex( sampler )], uv, dx, dy );
    }
};

// Layer textures come from the terrain heap; implicit derivatives choose mip levels.
struct TerrainFragmentSampler : ITerrainTextureSampler {
    uint mSampler;

    float4 Sample( uint texture, float2 coordinates, float2 dx, float2 dy ) {
        return terrainTextures[NonUniformResourceIndex( texture )].Sample( terrainSamplers[mSampler], coordinates );
    }
};

struct TerrainPoint {
    float3 mAlbedo;
    float mRoughness;
    float mMetalness;
    float3 mNormal;
    float mOcclusion;// decals'
    float3 mEmission;
    float3 mViewPosition;
};

// Discards where the ground has a hole or its graph cuts it out.
TerrainPoint EvaluateTerrainPoint( float height, float3 world, float3 normal, float2 uv, float4 position, CameraInfo camera,
    TerrainSurfaceData surface, bool waterRefraction ) {
    if ( IsTerrainOpen( GetDrawnTerrain(), uv ) ) {
        discard;
    }

    float3 n = normalize( normal );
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
    SetMaterialGraphView( graphInput, camera );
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

    TerrainPoint point;
    point.mViewPosition = mul( camera.mViewMatrix, float4( world, 1 ) ).xyz;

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

        uint channels = GetTerrainDecalChannels( surface );
        ApplyDecalBuffer( camera.mDecals, position.xy, channels, decals );
        ApplyClusteredDecals( decalTextures, camera.mDecals, point.mViewPosition, position, camera.mPlanes.xy, camera.mScreenDimensions.xy,
            receiver, channels, decals );

        albedo = decals.mBaseColor;
        roughness = decals.mRoughness;
        metallic = decals.mMetallic;
        n = decals.mNormal;
    }

    if ( !waterRefraction ) {
        WeatheredSurface weathered;
        weathered.mColor = albedo;
        weathered.mMetalness = metallic;
        weathered.mRoughness = roughness;
        weathered.mNormal = n;
        weathered.mCover = 0.0;
        weathered = ApplyWeather( camera.mWeather, weathered, world, normalize( normal ), kAutomaticPorosity, GetWeatherFootprint( length( camera.mViewPosition.xyz - world ) ) );
        albedo = weathered.mColor;
        metallic = weathered.mMetalness;
        roughness = weathered.mRoughness;
        n = weathered.mNormal;
    }

    point.mAlbedo = albedo;
    point.mRoughness = clamp( roughness, .04, 1 );
    point.mMetalness = metallic;
    point.mNormal = n;
    point.mOcclusion = decals.mOcclusion;
    point.mEmission = decals.mEmission;
    if ( ( graph.mMask & GraphEmissionColor ) != 0 ) {
        point.mEmission += graph.mEmission.rgb * graph.mSurface.z;
    }
    return point;
}

// The elevation colors and the lines and dots of the grid, over whatever the ground looks like: color
// times share, and its share.
float4 GetTerrainDebugColor( float height, float2 grid, bool showsElevation ) {
    float4 shown = float4( 0.0 );
    if ( showsElevation ) {
        TerrainElevationColors palette = parameters.mElevationColors[0];
        shown = float4( height < .5 ? lerp( palette.mLow.rgb, palette.mMiddle.rgb, saturate( height * 2 ) ) : lerp( palette.mMiddle.rgb, palette.mHigh.rgb, saturate( height * 2 - 1 ) ), 1.0 );
    }

    // Like the water debug view, draw cell edges and vertex dots in pixel units.
    // Both are part of the depth-tested terrain surface; hidden vertices stay hidden.
    const float4 debugColor = float4( 0.0, 1.0, 0.0, 1.0 );
    float2 derivative = max( fwidth( grid ), 1e-5 );
    float2 distance = abs( grid - round( grid ) ) / derivative;
    float visibility = 1.0 - smoothstep( 0.5, 1.5, max( derivative.x, derivative.y ) );

    if ( IsDebugView( TerrainDebugFlag::eGridLines ) ) {
        shown = lerp( shown, debugColor, ( 1.0 - smoothstep( 0.4, 1.2, min( distance.x, distance.y ) ) ) * visibility );
    }

    if ( IsDebugView( TerrainDebugFlag::eVertices ) ) {
        shown = lerp( shown, debugColor, ( 1.0 - smoothstep( 1.8, 2.8, length( distance ) ) ) * visibility );
    }

    return shown;
}
