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

// Visualize how many lights ( or decals ) affect the cluster under this pixel. The selected mode
// either replaces scene color or blends the heatmap over it. Decal lists count every decal that
// touched the cluster ( base/ClusterLists_Helpers ).

#pragma once

#include "base/Base.slang"
#include "base/ClusterHeatmap_Helpers.slang"
#include "base/Decal_Helpers.slang"
#include "base/Memory_Helpers.slang"

struct HeatmapParams {
    BufferReference<CameraInfo> mCamera;
    uint mSceneTexture;
    uint mDepthTexture;
    uint mSampler;
    uint mMode;
    float mOpacity;
    uint mSource;
    uint64_t mDecals;// DecalFrame, read when mSource is kDecalSource
};

// HeatmapParams::mSource ( ClusterHeatmapSource in PresentationModule.cc ).
static const uint kLightSource = 0;
static const uint kDecalSource = 1;
static const uint kLightContributionSource = 2;

// This many decals in one cluster show red.
static const uint kDecalScale = 32;

// The color of a cluster's list; striped where the pool was too small for all of it.
float3 GetClusterListColor( uint64_t lists, uint capacity, uint cluster, uint scale, float2 pixel ) {
    uint total = LoadClusterItemTotal( lists, cluster );
    return ClusterHeatmapColor( total, scale, LoadClusterRange( lists, capacity, cluster ).mCount < total, pixel );
}

float3 GetDecalClusterColor( uint64_t frameAddress, uint cluster, float2 pixel ) {
    DecalFrame frame = ( DecalFrame )0;
    if ( frameAddress != 0 ) {
        frame = LoadDecalFrame( frameAddress );
    }

    if ( frame.mCount == 0 || frame.mGrid.w == 0 ) {
        return ClusterHeatmapColor( 0, kDecalScale, false, pixel );
    }

    return GetClusterListColor( frame.mLists, frame.mCapacity, cluster, kDecalScale, pixel );
}

MKT_DECLARE_PUSH_CONSTANT( HeatmapParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_SAMPLERS samplers;

// The surface's world position at a pixel, from the prepass depth.
float3 LoadSurfacePosition( int2 pixel, int2 size, float4x4 inverseViewProjection, out float depth ) {
    pixel = clamp( pixel, int2( 0 ), size - 1 );
    depth = textures[parameters.mDepthTexture].Load( int3( pixel, 0 ) ).r;

    return ClusterHeatmapWorldPosition( ( float2( pixel ) + 0.5 ) / float2( size ), depth, inverseViewProjection );
}

// The surface normal from neighbouring depths, facing the viewer. Per axis it takes the side
// whose depth is closer to the centre's, so silhouettes don't bend the normal toward the
// background ( the G-buffer's normals aren't always rendered ).
float3 ReconstructSurfaceNormal( int2 pixel, int2 size, float3 position, float depth, float4x4 inverseViewProjection, float3 eye ) {
    float leftDepth, rightDepth, upDepth, downDepth;
    float3 left = LoadSurfacePosition( pixel - int2( 1, 0 ), size, inverseViewProjection, leftDepth );
    float3 right = LoadSurfacePosition( pixel + int2( 1, 0 ), size, inverseViewProjection, rightDepth );
    float3 up = LoadSurfacePosition( pixel - int2( 0, 1 ), size, inverseViewProjection, upDepth );
    float3 down = LoadSurfacePosition( pixel + int2( 0, 1 ), size, inverseViewProjection, downDepth );

    float3 alongX = abs( rightDepth - depth ) < abs( leftDepth - depth ) ? right - position : position - left;
    float3 alongY = abs( downDepth - depth ) < abs( upDepth - depth ) ? down - position : position - up;
    float3 normal = normalize( cross( alongX, alongY ) );

    return dot( normal, eye - position ) < 0.0 ? -normal : normal;
}

// How many of the point's lights reach this surface.
uint CountContributingLights( CameraInfo camera, float3 viewPosition, float4 fragCoord, float3 position, float3 normal ) {
    LightIterator lights = GetLights( camera, viewPosition, fragCoord );
    LightInfo light;
    uint count = 0;

    while ( GetNextLight( lights, position, light ) ) {
        count += LightReachesSurface( light, position, normal ) ? 1u : 0u;
    }

    return count;
}

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    CameraInfo camera = parameters.mCamera[0];
    LightGridFrame lightGrid = LoadBufferValue<LightGridFrame>( camera.mLights, 0 );

    static const uint kHeatmapMode = 0;
    static const uint kGridMode = 2;
    bool overlay = parameters.mMode != kHeatmapMode;
    bool grid = parameters.mMode == kGridMode;
    float2 gridCoverage = float2( 0.0 );

    if ( grid ) {
        // Evaluate derivatives before any per-pixel early return at sky/depth edges.
        gridCoverage = ClusterGridCoverage( uv, float2( lightGrid.mGrid.xy ) );
    }
    float3 sceneColor = float3( 0.0 );
    if ( overlay ) {
        sceneColor = textures[parameters.mSceneTexture].SampleLevel( samplers[parameters.mSampler], uv, 0 ).rgb;
    }

    uint width;
    uint height;
    textures[parameters.mDepthTexture].GetDimensions( width, height );
    int2 pixel = clamp( int2( uv * float2( width, height ) ), int2( 0 ), int2( width, height ) - 1 );
    float depth = textures[parameters.mDepthTexture].Load( int3( pixel, 0 ) ).r;
    float3 background = overlay ? sceneColor : float3( 0.015 );
    if ( depth >= 1.0 || lightGrid.mGrid.w == 0 ) {
        // No opaque surface: there is no surface cluster to visualize. Sky
        // stays unchanged in overlay mode and dark in the standalone heatmap.
        return float4( grid ? ComposeClusterGrid( background, gridCoverage ) : background, 1.0 );
    }

    float2 pixelUv = ( float2( pixel ) + 0.5 ) / float2( width, height );
    float3 viewPosition = ClusterHeatmapViewPosition( pixelUv, depth, camera.mInverseProjection );
    if ( viewPosition.z >= 0.0 ) {
        return float4( grid ? ComposeClusterGrid( background, gridCoverage ) : background, 1.0 );
    }

    float4 fragCoord = float4( pixelUv * camera.mScreenDimensions.xy, 0.0, 1.0 );
    uint index = GetLightCluster( lightGrid, camera, viewPosition, fragCoord );
    float3 heat;
    if ( parameters.mSource == kLightContributionSource ) {
        // The eye: where the pixel's ray starts, on the near plane ( depth 0 ), so orthographic views work too.
        int2 size = int2( width, height );
        float3 position = ClusterHeatmapWorldPosition( pixelUv, depth, camera.mInverseViewProjection );
        float3 eye = ClusterHeatmapWorldPosition( pixelUv, 0.0, camera.mInverseViewProjection );
        float3 normal = ReconstructSurfaceNormal( pixel, size, position, depth, camera.mInverseViewProjection, eye );
        uint count = CountContributingLights( camera, viewPosition, fragCoord, position, normal );
        heat = ClusterHeatmapColor( count, kContributingLightsScale, false, float2( pixel ) );
    }
    else if ( parameters.mSource == kDecalSource ) {
        heat = GetDecalClusterColor( parameters.mDecals, index, float2( pixel ) );
    }
    else {
        heat = GetClusterListColor( lightGrid.mLists, lightGrid.mCapacity, index, kClusterLightsScale, float2( pixel ) );
    }
    float3 color = ComposeClusterHeatmap( sceneColor, heat, overlay, parameters.mOpacity );
    return float4( grid ? ComposeClusterGrid( color, gridCoverage ) : color, 1.0 );
}
