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
// touched the cluster ( base/DecalCulling_Helpers ), so a count past their capacity is an overflow.

#pragma once

#include "base/Base.slang"
#include "base/ClusterHeatmap_Helpers.slang"
#include "base/Decal_Helpers.slang"
#include "base/Memory_Helpers.slang"

struct HeatmapParams {
    BufferReference<Cluster> mClusters;
    BufferReference<CameraInfo> mCamera;
    float4 mGridSize;
    uint mSceneTexture;
    uint mDepthTexture;
    uint mSampler;
    uint mClusterCount;
    uint mMode;
    float mOpacity;
    uint mSource;
    uint mPadding;
    uint64_t mDecals;// DecalFrame, read when mSource is kDecalSource
    BufferReference<LightInfo> mLights;// read when mSource is kLightContributionSource
    uint mActiveLightCount;
    uint mPadding2;
};

// HeatmapParams::mSource ( ClusterHeatmapSource in PresentationModule.cc ).
static const uint kLightSource = 0;
static const uint kDecalSource = 1;
static const uint kLightContributionSource = 2;

// Every decal binned into the cluster ( the list's count is not clamped ); 0 without decals.
uint LoadDecalClusterTotal( uint64_t frameAddress, uint cluster ) {
    if ( frameAddress == 0 ) {
        return 0;
    }

    DecalFrame frame = LoadDecalFrame( frameAddress );
    if ( frame.mCount == 0 || frame.mClusters == 0 || cluster >= frame.mClusterCount ) {
        return 0;
    }

    return LoadBufferValue<uint>( frame.mClusters, cluster * GetClusterItemListStride( kDecalMaxPerCluster ) );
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

// How many of the cluster's lights reach this surface point.
uint CountContributingLights( uint cluster, float3 position, float3 normal ) {
    ClusterHeader header = LoadClusterHeader( parameters.mClusters.address, cluster );
    ClusterLightIterator lights = GetClusterLightIterator( parameters.mClusters.address, cluster, header, parameters.mActiveLightCount );
    uint count = 0;

    for ( uint step = 0; step < parameters.mActiveLightCount; ++step ) {
        uint lightIndex;

        if ( !GetNextClusterLight( lights, lightIndex ) ) {
            break;
        }

        if ( lightIndex < parameters.mActiveLightCount && LightReachesSurface( parameters.mLights[lightIndex], position, normal ) ) {
            ++count;
        }
    }

    return count;
}

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    static const uint kHeatmapMode = 0;
    static const uint kGridMode = 2;
    bool overlay = parameters.mMode != kHeatmapMode;
    bool grid = parameters.mMode == kGridMode;
    float2 gridCoverage = float2( 0.0 );

    if ( grid ) {
        // Evaluate derivatives before any per-pixel early return at sky/depth edges.
        gridCoverage = ClusterGridCoverage( uv, parameters.mGridSize.xy );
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
    if ( depth >= 1.0 || parameters.mClusterCount == 0 || any( parameters.mGridSize.xyz < 1.0 ) ) {
        // No opaque surface: there is no surface cluster to visualize. Sky
        // stays unchanged in overlay mode and dark in the standalone heatmap.
        return float4( grid ? ComposeClusterGrid( background, gridCoverage ) : background, 1.0 );
    }

    CameraInfo camera = parameters.mCamera[0];
    float2 pixelUv = ( float2( pixel ) + 0.5 ) / float2( width, height );
    float3 viewPosition = ClusterHeatmapViewPosition( pixelUv, depth, camera.mInverseProjection );
    if ( viewPosition.z >= 0.0 ) {
        return float4( grid ? ComposeClusterGrid( background, gridCoverage ) : background, 1.0 );
    }

    uint index =
            ComputeTileIndex( viewPosition, parameters.mGridSize.xyz, camera.mPlanes.xy,
                              float4( pixelUv * camera.mScreenDimensions.xy, 0.0, 1.0 ), camera.mScreenDimensions.xy );
    if ( index >= parameters.mClusterCount ) {
        return float4( grid ? ComposeClusterGrid( background, gridCoverage ) : background, 1.0 );
    }

    float3 heat;
    if ( parameters.mSource == kLightContributionSource ) {
        // The eye: where the pixel's ray starts, on the near plane ( depth 0 ), so orthographic views work too.
        int2 size = int2( width, height );
        float3 position = ClusterHeatmapWorldPosition( pixelUv, depth, camera.mInverseViewProjection );
        float3 eye = ClusterHeatmapWorldPosition( pixelUv, 0.0, camera.mInverseViewProjection );
        float3 normal = ReconstructSurfaceNormal( pixel, size, position, depth, camera.mInverseViewProjection, eye );
        uint count = CountContributingLights( index, position, normal );
        heat = ClusterHeatmapColor( count, kContributingLightsScale, false, float2( pixel ) );
    }
    else if ( parameters.mSource == kDecalSource ) {
        uint total = LoadDecalClusterTotal( parameters.mDecals, index );
        heat = ClusterHeatmapColor( total, kDecalMaxPerCluster, total > kDecalMaxPerCluster, float2( pixel ) );
    }
    else {
        // Read only the header; do not copy the cluster's large light-index array.
        ClusterHeader cluster = LoadClusterHeader( parameters.mClusters.address, index );
        heat = ClusterHeatmapColor( cluster.mCount, cluster.mPadding[0] != 0, float2( pixel ) );
    }
    float3 color = ComposeClusterHeatmap( sceneColor, heat, overlay, parameters.mOpacity );
    return float4( grid ? ComposeClusterGrid( color, gridCoverage ) : color, 1.0 );
}
