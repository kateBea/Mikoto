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

// Bakes terrain virtual texture pages ( base/TerrainVirtual_Helpers ). One thread per slot texel,
// border included: the texel's landscape UV gives the height-field point ( TerrainField_Helpers ),
// where the terrain layers are blended exactly as TerrainPlane_Frag would, with explicit
// gradients one texel wide, and the result written to the cache.

#include "base/Memory_Helpers.slang"
#include "base/TerrainMaterial_Helpers.slang"
#include "base/TerrainField_Helpers.slang"
#include "base/TerrainVirtual_Helpers.slang"

static const uint kBakeGroupSize = 8;// kTerrainVirtualSlotTexels is a multiple of it.

struct BakeParameters {
    Pointer mBakes;
    Pointer mSurfaces;
    Pointer mVertices;
    uint mAlbedo;
    uint mNormal;
};

MKT_DECLARE_PUSH_CONSTANT( BakeParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) bakeTextures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) bakeTargets;
MKT_DECLARE_SAMPLERS bakeSamplers;

// Layer textures with the texel's own footprint: compute has no implicit derivatives.
struct TerrainBakeSampler : ITerrainTextureSampler {
    uint mSampler;

    float4 Sample( uint texture, float2 coordinates, float2 dx, float2 dy ) {
        return bakeTextures[NonUniformResourceIndex( texture )].SampleGrad( bakeSamplers[mSampler], coordinates, dx, dy );
    }
};

[shader( "compute" )]
[numthreads( kBakeGroupSize, kBakeGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    TerrainVirtualBake bake = LoadBufferValue<TerrainVirtualBake>( parameters.mBakes, thread.z * sizeof( TerrainVirtualBake ) );
    TerrainSurfaceData surface = LoadBufferValue<TerrainSurfaceData>( parameters.mSurfaces, bake.mSurface * sizeof( TerrainSurfaceData ) );

    TerrainField field;
    field.mWorld = bake.mWorld;
    field.mVertices = parameters.mVertices;
    field.mFirstVertex = bake.mFirstVertex;
    field.mColumns = bake.mColumns;
    field.mRows = bake.mRows;

    float2 uv = GetTerrainVirtualBakeUv( bake, thread.xy );
    TerrainFieldSample point = SampleTerrainField( field, uv );

    // One texel of this page, in UV and then in world space.
    float2 texel = bake.mUvSize / float( kTerrainVirtualPageTexels );
    float3 dx = point.mWorldDu * texel.x;
    float3 dy = point.mWorldDv * texel.y;

    TerrainBakeSampler textures = { surface.mControls.x };
    TerrainLayerShading layers = EvaluateTerrainLayers( textures, surface, point.mWorld, dx, dy, point.mNormal, uv, point.mHeight );

    uint2 origin = uint2( bake.mSlot % kTerrainVirtualAtlasSlots, bake.mSlot / kTerrainVirtualAtlasSlots ) * kTerrainVirtualSlotTexels;
    uint2 target = origin + thread.xy;

    // sqrt( albedo ) spends the 8 bits where dark colours need them; the reader squares it.
    bakeTargets[parameters.mAlbedo][target] = float4( sqrt( saturate( layers.mAlbedo ) ), saturate( layers.mRoughness ) );
    bakeTargets[parameters.mNormal][target] = float4( EncodeTerrainVirtualNormal( layers.mNormal ), 0, 1 );
}
