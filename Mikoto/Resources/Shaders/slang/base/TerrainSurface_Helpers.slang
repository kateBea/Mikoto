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

// CPU-mirrored terrain layers and paint-weight access. The sampled layer weights drive terrain
// material blending and grass placement masks.

#pragma once

#include "ColorGradient_Helpers.slang"
#include "MaterialGraph_Helpers.slang"
#include "Memory_Helpers.slang"

// Matches kTerrainSurfaceLayerCount on the CPU.
static const uint kTerrainMaterialLayerCount = 8;

// How much of each layer a point has; they add up to one.
struct TerrainWeights {
    float mLayers[kTerrainMaterialLayerCount];
};

struct TerrainLayerData {
    float4 mTintRoughness;
    float4 mUVNormalSlope;
    float4 mHeightRange; // Lowest, highest; z is 1 when height and slope place the layer; w the metres its
                         // height map raises the ground near the camera.
    uint4 mTextures;
};

// Grass seen from further away than its blades reach ( ApplyFarGrass ).
struct TerrainFarGrass {
    float4 mRootColor;  // w: how much of the ground it covers; 0 without grass
    float4 mMidColor;   // w: dryness
    float4 mTipColor;   // w: roughness
    float4 mDryColor;   // w: colour variation
    float4 mLimits;     // lowest and highest place, cosine of the steepest slope, size of its patches
    float4 mRange;      // where the ground starts to look like grass, and where it does fully
    uint4 mLayer;       // the material layer it grows on
};

struct TerrainSurfaceData {
    TerrainLayerData mLayers[kTerrainMaterialLayerCount];
    float4 mOptions;
    uint4 mWeights;
    uint4 mEnvironment;
    float4 mLighting;       // y the environment's intensity, z the shadow records, w 1 for an unlit overlay
    uint4 mControls;
    uint64_t mWeightBuffer;
    uint64_t mShadowBuffer;
    uint64_t mVirtualTexture;// TerrainVirtualRecord ( base/TerrainVirtual_Helpers ), or 0.
    uint64_t mHoles;        // one bit per quad ( TerrainGrid ), or 0.
    uint2 mHoleSize;        // quads
    uint2 mPadding;
    TerrainFarGrass mGrass;
    float4 mRelief;         // x the detail range ( TerrainLodRecord ), 0 without raised layers; y the finest mesh's metres per vertex
    ColorGradientSettings mElevationGradient;
    MaterialGraphBinding mGraph;
};

// Whether the ground is open at a landscape UV, for hits that know no terrain grid.
bool IsTerrainSurfaceOpen( TerrainSurfaceData surface, float2 uv ) {
    if ( surface.mHoles == 0 ) {
        return false;
    }

    uint2 quad = min( uint2( saturate( uv ) * float2( surface.mHoleSize ) ), surface.mHoleSize - 1 );
    uint index = quad.y * surface.mHoleSize.x + quad.x;
    return ( LoadBufferValue<uint>( surface.mHoles, ( index / 32 ) * sizeof( uint ) ) >> ( index % 32 ) & 1u ) != 0;
}

// mControls: x the layer sampler, y the height map's rows, z the decal layers the terrain receives
// ( scene::kDecalLayer* ), w the decal channels it takes ( scene::kDecalChannel* ).
uint GetTerrainDecalLayers( TerrainSurfaceData surface ) {
    return surface.mControls.z;
}

uint GetTerrainDecalChannels( TerrainSurfaceData surface ) {
    return surface.mControls.w;
}

// A paint map texel: eight bytes, one per layer.
TerrainWeights LoadTerrainWeights( TerrainSurfaceData surface, uint2 texel ) {
    uint2 packed = LoadBufferValue<uint2>( surface.mWeightBuffer, ( surface.mWeights.z + texel.y * surface.mWeights.x + texel.x ) * sizeof( uint2 ) );
    TerrainWeights weights;

    for ( uint layer = 0; layer < kTerrainMaterialLayerCount; ++layer ) {
        weights.mLayers[layer] = float( packed[layer / 4] >> ( layer % 4 * 8 ) & 0xffu ) / 255.0;
    }

    return weights;
}

// Layer weights at a terrain point. Painted terrains bilinearly filter their weight map; otherwise
// each automatic layer i is procedural, from its height band [ lo, hi ] (softened by w) and the
// slope s = smoothstep( 0.15, 0.65, 1 - |n_y| ):
//
//   band_i = smoothstep( lo - w, lo + w, h ) ( 1 - smoothstep( hi - w, hi + w, h ) )
//   w_i    = lerp( band_i ( 1 - s ), s, slopePreference_i )
//
// Weights are normalized to sum to one; an empty result selects layer 0. Grass masks and
// terrain shading share this query, so they agree on the authored layer coverage.
TerrainWeights GetTerrainWeights( TerrainSurfaceData surface, float2 uv, float height, float normalY ) {
    TerrainWeights weights = {};

    if ( surface.mWeights.x >= 2 && surface.mWeights.y >= 2 ) {
        float2 pixel = saturate( uv ) * float2( surface.mWeights.xy - 1 );
        uint2 low = uint2( floor( pixel ) );
        uint2 high = min( low + 1, surface.mWeights.xy - 1 );
        float2 blend = frac( pixel );
        TerrainWeights a = LoadTerrainWeights( surface, low );
        TerrainWeights b = LoadTerrainWeights( surface, uint2( high.x, low.y ) );
        TerrainWeights c = LoadTerrainWeights( surface, uint2( low.x, high.y ) );
        TerrainWeights d = LoadTerrainWeights( surface, high );

        for ( uint layer = 0; layer < kTerrainMaterialLayerCount; ++layer ) {
            weights.mLayers[layer] = lerp( lerp( a.mLayers[layer], b.mLayers[layer], blend.x ), lerp( c.mLayers[layer], d.mLayers[layer], blend.x ), blend.y );
        }
    }
    else {
        float width = max( surface.mOptions.x, .001 );
        float slope = smoothstep( .15, .65, 1 - abs( normalY ) );

        for ( uint layer = 0; layer < kTerrainMaterialLayerCount; ++layer ) {
            TerrainLayerData source = surface.mLayers[layer];
            float low = smoothstep( source.mHeightRange.x - width, source.mHeightRange.x + width, height );
            float high = 1 - smoothstep( source.mHeightRange.y - width, source.mHeightRange.y + width, height );
            weights.mLayers[layer] = source.mHeightRange.z * lerp( low * high * ( 1 - slope ), slope, saturate( source.mUVNormalSlope.w ) );
        }
    }

    float total = 0;
    for ( uint layer = 0; layer < kTerrainMaterialLayerCount; ++layer ) {
        total += weights.mLayers[layer];
    }

    if ( total <= 1e-6 ) {
        weights = {};
        weights.mLayers[0] = 1;
        return weights;
    }

    for ( uint layer = 0; layer < kTerrainMaterialLayerCount; ++layer ) {
        weights.mLayers[layer] /= total;
    }

    return weights;
}
