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

// Terrain layer shading shared by the raster terrain ( TerrainPlane_Frag ) and ray-traced terrain
// hits ( PathTracing_Surface ), so both see the same surface.
//
// Every layer is projected three ways and blended by the surface normal n ( triplanar ):
//
//   w = |n|^4 / sum( |n|^4 ),   c = w.x T( p.zy s ) + w.y T( p.xz s ) + w.z T( p.xy s )
//
// with p the world position and s the layer's UV scale. Layer weights come from the paint map
// or the height/slope rules ( GetTerrainWeights ), optionally sharpened by the layers' detail
// heights; the blended albedo then takes the elevation gradient at p.y.
//
// The caller owns the texture heap and the footprint: raster fragments sample with implicit
// derivatives, ray stages with the hit's world footprint ( dp/dx, dp/dy ) carried into each
// projection exactly like p ( d( p.zy s ) = dp.zy s ).

#pragma once

#include "ColorGradient_Helpers.slang"
#include "GrassFlow_Helpers.slang"
#include "TerrainSurface_Helpers.slang"

interface ITerrainTextureSampler {
    /** Samples one layer texture at projected coordinates with their screen footprint. */
    float4 Sample( uint texture, float2 coordinates, float2 dx, float2 dy );
};

// Layers below this weight are skipped: less than half of a paint step.
static const float kTerrainSmallestWeight = .002;

struct TerrainLayerShading {
    float3 mAlbedo;
    float mRoughness;
    float3 mNormal;// input normal with the layers' normal-map detail
};

// sRGB decode for layers whose albedo is stored encoded ( mTextures.w bit 0 ).
float3 TerrainLinearColor( float3 color ) {
    return select( color <= .04045, color / 12.92, pow( ( color + .055 ) / 1.055, 2.4 ) );
}

float3 TerrainProjectionWeights( float3 normal ) {
    float3 weights = pow( abs( normal ), 4 );
    return weights / max( dot( weights, 1 ), 1e-5 );
}

float4 TerrainTriplanar<S : ITerrainTextureSampler>( S textures, uint index, float3 world, float3 dx, float3 dy,
    float3 normal, float2 scale ) {
    float3 weights = TerrainProjectionWeights( normal );

    return textures.Sample( index, world.zy * scale, dx.zy * scale, dy.zy * scale ) * weights.x +
           textures.Sample( index, world.xz * scale, dx.xz * scale, dy.xz * scale ) * weights.y +
           textures.Sample( index, world.xy * scale, dx.xy * scale, dy.xy * scale ) * weights.z;
}

/** Blends the terrain layers at a surface point.
 * @param world World position; dx and dy its footprint ( zero where the sampler derives its own ).
 * @param normal Unit surface normal before layer detail.
 * @param uv Landscape UV ( 0..1 over the grid ), for the paint map.
 * @param height Terrain height in units of the height scale, for the height rules. */
TerrainLayerShading EvaluateTerrainLayers<S : ITerrainTextureSampler>( S textures, TerrainSurfaceData surface,
    float3 world, float3 dx, float3 dy, float3 normal, float2 uv, float height ) {
    float3 n = normal;
    TerrainWeights weights = GetTerrainWeights( surface, uv, height, n.y );

    // First gather per-layer albedo and height detail using each layer mapping; layers that aren't
    // here cost nothing. The following weight normalization determines which terrain materials
    // contribute.
    float3 colors[kTerrainMaterialLayerCount];
    float detailHeights[kTerrainMaterialLayerCount];
    float highest = -1e4;

    for ( uint layer = 0; layer < kTerrainMaterialLayerCount; ++layer ) {
        TerrainLayerData material = surface.mLayers[layer];
        colors[layer] = material.mTintRoughness.rgb;
        detailHeights[layer] = .5;

        if ( weights.mLayers[layer] <= kTerrainSmallestWeight ) {
            weights.mLayers[layer] = 0;
            continue;
        }

        if ( material.mTextures.x != 0xffffffffu ) {
            float3 sampled = TerrainTriplanar( textures, material.mTextures.x, world, dx, dy, n, material.mUVNormalSlope.xy ).rgb;
            colors[layer] *= ( material.mTextures.w & 1u ) != 0 ? TerrainLinearColor( sampled ) : sampled;
        }

        if ( material.mTextures.z != 0xffffffffu ) {
            detailHeights[layer] = TerrainTriplanar( textures, material.mTextures.z, world, dx, dy, n, material.mUVNormalSlope.xy ).r;
        }

        highest = max( highest, weights.mLayers[layer] + detailHeights[layer] );
    }

    // Height blending: the layers whose detail reaches near the highest one show.
    float total = 0;

    for ( uint layer = 0; layer < kTerrainMaterialLayerCount; ++layer ) {
        if ( surface.mOptions.z > .5 ) {
            weights.mLayers[layer] *= max( weights.mLayers[layer] + detailHeights[layer] - highest + max( surface.mOptions.y, .001 ), 0 );
        }

        total += weights.mLayers[layer];
    }

    TerrainLayerShading shading;
    shading.mAlbedo = 0;
    shading.mRoughness = 0;
    float3 perturbation = 0;

    for ( uint layer = 0; layer < kTerrainMaterialLayerCount; ++layer ) {
        float weight = weights.mLayers[layer] / max( total, 1e-6 );

        if ( weight <= 0 ) {
            continue;
        }

        TerrainLayerData material = surface.mLayers[layer];
        shading.mAlbedo += colors[layer] * weight;
        shading.mRoughness += material.mTintRoughness.w * weight;

        if ( material.mTextures.y != 0xffffffffu ) {
            float2 scale = material.mUVNormalSlope.xy;
            float2 nx = textures.Sample( material.mTextures.y, world.zy * scale, dx.zy * scale, dy.zy * scale ).xy * 2 - 1;
            float2 ny = textures.Sample( material.mTextures.y, world.xz * scale, dx.xz * scale, dy.xz * scale ).xy * 2 - 1;
            float2 nz = textures.Sample( material.mTextures.y, world.xy * scale, dx.xy * scale, dy.xy * scale ).xy * 2 - 1;
            float3 projections = TerrainProjectionWeights( n );

            // Rotate each projection's tangent axes into world space before
            // combining detail; flat normal maps retain the geometric slope.
            float3 detail = float3( 0, nx.y, nx.x ) * projections.x +
                            float3( ny.x, 0, ny.y ) * projections.y + float3( nz.x, nz.y, 0 ) * projections.z;
            detail -= n * dot( n, detail );
            perturbation += detail * material.mUVNormalSlope.z * weight;
        }
    }

    shading.mAlbedo = ApplyColorGradient( float4( shading.mAlbedo, 1.0 ), surface.mElevationGradient, world.y ).rgb;
    shading.mNormal = normalize( n + perturbation );

    return shading;
}

// The height on a blade whose colour stands for the whole blade, seen from afar.
static const float kFarGrassHeight = .65;

// Blades face every way and let light through, so a field is brighter than ground lit from the
// same side ( Grass_Frag: half Lambert and transmission ).
static const float kFarGrassGain = 1.2;

/** Turns the ground into grass where it's too far away for blades: the blades' own colours with
 * patches as large as theirs, without the layers' relief. The blades thin out over the same range,
 * so the last ones stand on ground that already looks like them.
 * @param coverage How far it has gone, 0 to 1 ( GetFarGrassShare ). */
void ApplyFarGrass( TerrainSurfaceData surface, float coverage, float3 world, float3 normal, float2 uv, float height,
    inout float3 albedo, inout float roughness, inout float3 shadingNormal ) {
    TerrainFarGrass grass = surface.mGrass;

    if ( coverage * grass.mRootColor.w <= 0 || normal.y < grass.mLimits.z || world.y < grass.mLimits.x || world.y > grass.mLimits.y ) {
        return;
    }

    coverage *= grass.mRootColor.w * GetTerrainWeights( surface, uv, height, normal.y ).mLayers[grass.mLayer.x];
    float variation = GrassFlowNoise( world.xz / max( grass.mLimits.w, .1 ) );
    float3 color = GrassFlowColor( kFarGrassHeight, variation, grass.mRootColor.rgb, grass.mMidColor.rgb, grass.mTipColor.rgb,
        grass.mDryColor.rgb, grass.mMidColor.w, grass.mDryColor.w );

    albedo = lerp( albedo, color * kFarGrassGain, coverage );
    roughness = lerp( roughness, max( grass.mTipColor.w, .8 ), coverage );
    shadingNormal = normalize( lerp( shadingNormal, normal, coverage ) );
}

float GetFarGrassShare( TerrainSurfaceData surface, float distance ) {
    return smoothstep( surface.mGrass.mRange.x, surface.mGrass.mRange.y, distance );
}
