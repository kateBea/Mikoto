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

// Reconstruct the visible cluster and map its light count to a debug color. Composition
// supports a standalone heatmap and an overlay on existing scene radiance.

#pragma once

#include "Camera_Helpers.slang"
#include "ClusteringLights_Helpers.slang"
#include "PunctualLighting_Helpers.slang"

// The light contribution view's scale: this many lights reaching one pixel shows red.
static const uint kContributingLightsScale = 16;

float3 ClusterHeatmapViewPosition( float2 uv, float depth, float4x4 inverseProjection ) {
    // Undo the depth projection, not a perspective-only linearization formula.
    // NDC Y is up while render pixels/UVs start at the top-left. This matches
    // LightCullingAABBGen and also reconstructs orthographic camera depth correctly.
    float2 ndc = uv * float2( 2.0, -2.0 ) + float2( -1.0, 1.0 );
    float4 view = mul( inverseProjection, float4( ndc, depth, 1.0 ) );

    return view.xyz / view.w;
}

// A list of `capacity` entries holding `count`: the lights' lists hold 256, the decals' fewer.
// The same reconstruction in world space: inverse view-projection of the pixel's NDC and depth.
float3 ClusterHeatmapWorldPosition( float2 uv, float depth, float4x4 inverseViewProjection ) {
    float2 ndc = uv * float2( 2.0, -2.0 ) + float2( -1.0, 1.0 );
    float4 world = mul( inverseViewProjection, float4( ndc, depth, 1.0 ) );

    return world.xyz / world.w;
}

// Whether a light reaches a surface point with normal n: the range and spot cone test forward
// shading uses ( IsPunctualLightContributing ), then the surface faces it ( n · l > 0 ). Area
// lights count within their radius; directional lights wherever the surface faces them.
bool LightReachesSurface( LightInfo light, float3 worldPosition, float3 normal ) {
    if ( light.mActiveLightType == LIGHT_TYPE_INACTIVE ) {
        return false;
    }

    if ( light.mActiveLightType == LIGHT_TYPE_DIRECTIONAL ) {
        return dot( normal, -light.mDirection.xyz ) > 0.0;
    }

    float3 toLight = light.mPosition.xyz - worldPosition;

    if ( light.mActiveLightType == LIGHT_TYPE_AREA && light.mRadius > 0.0 && dot( toLight, toLight ) >= light.mRadius * light.mRadius ) {
        return false;
    }

    return IsPunctualLightContributing( light, worldPosition ) && dot( normal, toLight ) > 0.0;
}

float3 ClusterHeatmapColor( uint count, uint capacity, bool overflow, float2 pixel ) {
    if ( overflow ) {
        // mCount is capped at the list capacity. Overflow means forward shading
        // scans the entire active list, so distinguish it from a merely full list.
        bool stripe = ( ( ( uint( pixel.x ) + uint( pixel.y ) ) / 8u ) & 1u ) != 0;
        return stripe ? float3( 1.0, 0.0, 1.0 ) : float3( 0.4, 0.0, 0.4 );
    }

    // heat = log2( 1 + n ) / log2( 1 + capacity ), split into four colour segments. Log spacing exposes
    // differences in lightly populated clusters while still covering the full list.
    // Lights ( 256 ): approximately blue 0, green 16, red 256.
    float heat = saturate( log2( 1.0 + min( count, capacity ) ) / log2( 1.0 + float( capacity ) ) );
    float segment = heat * 4.0;
    if ( segment < 1.0 ) {
        return lerp( float3( 0.02, 0.12, 0.8 ), float3( 0.0, 0.75, 1.0 ), segment );
    }

    if ( segment < 2.0 ) {
        return lerp( float3( 0.0, 0.75, 1.0 ), float3( 0.05, 0.9, 0.2 ), segment - 1.0 );
    }

    if ( segment < 3.0 ) {
        return lerp( float3( 0.05, 0.9, 0.2 ), float3( 1.0, 0.85, 0.02 ), segment - 2.0 );
    }

    return lerp( float3( 1.0, 0.85, 0.02 ), float3( 1.0, 0.05, 0.02 ), segment - 3.0 );
}

float3 ClusterHeatmapColor( uint count, bool overflow, float2 pixel ) {
    return ClusterHeatmapColor( count, MAX_LIGHT_CLUSTERS, overflow, pixel );
}

float3 ComposeClusterHeatmap( float3 sceneColor, float3 heatColor, bool overlay, float opacity ) {
    // Both colors are already display colors. Do not tone-map the heat palette.
    return overlay ? lerp( sceneColor, heatColor, saturate( opacity ) ) : heatColor;
}

// Tile-border coverage. The distance to the nearest tile edge is converted to output pixels with
// fwidth, d = min( edge / fwidth( cell ) ), so the border width stays stable when the viewport or
// internal rendering size changes. x is the pale inner line, y the dark outline around it.
// X/Y are screen tiles; Z is selected separately from visible surface depth.
float2 ClusterGridCoverage( float2 uv, float2 gridSize ) {
    static const float kInnerHalfWidth = 0.35;
    static const float kOuterHalfWidth = 1.1;
    static const float kFeatherWidth = 0.7;

    float2 cell = uv * max( gridSize, float2( 1.0 ) );
    float2 edge = min( frac( cell ), 1.0 - frac( cell ) );
    float2 pixelWidth = max( fwidth( cell ), float2( 1e-6 ) );
    float distance = min( edge.x / pixelWidth.x, edge.y / pixelWidth.y );

    return 1.0 - smoothstep( float2( kInnerHalfWidth, kOuterHalfWidth ), float2( kInnerHalfWidth, kOuterHalfWidth ) + kFeatherWidth, float2( distance ) );
}

float3 ComposeClusterGrid( float3 color, float2 coverage ) {
    // A dark outline preserves the pale tile borders over bright scene pixels.
    color = lerp( color, float3( 0.01 ), coverage.y * 0.85 );
    return lerp( color, float3( 0.85, 0.95, 1.0 ), coverage.x );
}
