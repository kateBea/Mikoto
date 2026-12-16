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

// Matches the four authored material/paint channels in TerrainSurfaceData on the CPU.
static const uint kTerrainMaterialLayerCount = 4;

struct TerrainLayerData {
    float4 mTintRoughness;
    float4 mUVNormalSlope;
    float4 mHeightRange;
    uint4 mTextures;
};

struct TerrainSurfaceData {
    TerrainLayerData mLayers[kTerrainMaterialLayerCount];
    float4 mOptions;
    uint4 mWeights;
    uint4 mEnvironment;
    float4 mLighting;
    uint4 mControls;
    uint64_t mWeightBuffer;
    uint64_t mLightBuffer;
    uint64_t mShadowBuffer;
    uint64_t mVirtualTexture;// TerrainVirtualRecord ( base/TerrainVirtual_Helpers ), or 0.
    ColorGradientSettings mElevationGradient;
    MaterialGraphBinding mGraph;
};

// mControls: x the layer sampler, y the height map's rows, z the decal layers the terrain receives
// ( scene::kDecalLayer* ), w the decal channels it takes ( scene::kDecalChannel* ).
uint GetTerrainDecalLayers( TerrainSurfaceData surface ) {
    return surface.mControls.z;
}

uint GetTerrainDecalChannels( TerrainSurfaceData surface ) {
    return surface.mControls.w;
}

// Normalized layer weights at a terrain point. Painted terrains bilinearly filter their weight
// map; otherwise each layer i is procedural, from its height band [ lo, hi ] (softened by w)
// and the slope s = smoothstep( 0.15, 0.65, 1 - |n_y| ):
//
//   band_i = smoothstep( lo - w, lo + w, h ) ( 1 - smoothstep( hi - w, hi + w, h ) )
//   w_i    = lerp( band_i ( 1 - s ), s, slopePreference_i )
//
// Weights are normalized to sum to one; an empty result selects layer 0. Grass masks and
// terrain shading share this query, so they agree on the authored layer coverage.
float4 TerrainWeights( TerrainSurfaceData surface, float2 uv, float height, float normalY ) {
    float4 weights = 0;

    if ( surface.mWeights.x >= 2 && surface.mWeights.y >= 2 ) {
        float2 pixel = saturate( uv ) * float2( surface.mWeights.xy - 1 );
        uint2 lo = uint2( floor( pixel ) );
        uint2 hi = min( lo + 1, surface.mWeights.xy - 1 );
        float2 blend = frac( pixel );

        uint offset = surface.mWeights.z;
        float4 a = LoadBufferValue<float4>( surface.mWeightBuffer, 16 * ( offset + lo.y * surface.mWeights.x + lo.x ) );
        float4 b = LoadBufferValue<float4>( surface.mWeightBuffer, 16 * ( offset + lo.y * surface.mWeights.x + hi.x ) );
        float4 c = LoadBufferValue<float4>( surface.mWeightBuffer, 16 * ( offset + hi.y * surface.mWeights.x + lo.x ) );
        float4 d = LoadBufferValue<float4>( surface.mWeightBuffer, 16 * ( offset + hi.y * surface.mWeights.x + hi.x ) );
        weights = lerp( lerp( a, b, blend.x ), lerp( c, d, blend.x ), blend.y );
    }
    else {
        float width = max( surface.mOptions.x, .001 );
        float slope = smoothstep( .15, .65, 1 - abs( normalY ) );

        for ( uint layer = 0; layer < kTerrainMaterialLayerCount; ++layer ) {
            TerrainLayerData source = surface.mLayers[layer];
            float low = smoothstep( source.mHeightRange.x - width, source.mHeightRange.x + width, height );
            float high = 1 - smoothstep( source.mHeightRange.y - width, source.mHeightRange.y + width, height );
            weights[layer] = lerp( low * high * ( 1 - slope ), slope, saturate( source.mUVNormalSlope.w ) );
        }
    }

    float total = dot( weights, 1 );

    return total > 1e-6 ? weights / total : float4( 1, 0, 0, 0 );
}
