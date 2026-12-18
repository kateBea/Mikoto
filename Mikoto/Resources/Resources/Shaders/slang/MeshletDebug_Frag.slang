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

#include "base/MeshletDebug_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_PUSH_CONSTANT( MeshletDebugParameters, parameters );

[shader( "fragment" )]
float4 main( MeshletDebugVertex input, uint primitiveId : SV_PrimitiveID,
    bool frontFacing : SV_IsFrontFace ) : SV_Target0 {
    // Preserve material coverage so alpha-cut leaves and mirrored/two-sided
    // instances agree with the regular geometry passes in both diagnostic paths.
    if ( MaterialBackfaceDiscard( input.mFaceFlags, frontFacing ) ) {
        discard;
    }

    MaterialParameters material = LoadMaterial( parameters.mMaterials, input.mMaterialIndex );

    float2 graphUV = input.mUv0 * material.mUvTransform.xy + material.mUvTransform.zw;
    MaterialGraphInputs graphInput = GetSurfaceGraphInputs( graphUV, input.mGraphPosition,
        normalize( input.mGraphNormal ), input.mGraphColor,
        ddx( graphUV ), ddy( graphUV ), ddx( input.mGraphPosition ), ddy( input.mGraphPosition ) );
    MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
    ApplySurfaceGraphFactors( material, EvaluateMaterialGraph( graphBinding, graphInput,
        samplers[parameters.mSampler], GraphOpacity ) );
    if ( material.mAlphaMask != PBR_ALPHA_OPAQUE ) {
        int textureIndex = MaterialAlphaTexture( material );
        float alpha = textureIndex == INVALID_TEXTURE_INDEX ? 1.0f :
            textures[NonUniformResourceIndex( textureIndex )].Sample( samplers[parameters.mSampler],
                MaterialAlphaUV( material, input.mUv0, input.mUv1 ) ).a;

        if ( MaterialAlphaDiscard( material, MaterialAlpha( material, alpha, input.mVertexAlpha ) ) ) {
            discard;
        }
    }

    // Both paths retain original triangle IDs and execute this same lookup.
    // A faster color path must not be mistaken for faster mesh processing.
    uint64_t meshlets = LoadGeometryScene( parameters.mScene ).mMeshlets;
    uint meshletId = LoadBufferValue<uint>( meshlets, input.mMeshletTriangleIds + primitiveId * sizeof( uint ) );

    // Stable per-meshlet pseudo-random colors; neither camera motion nor frame
    // number changes the palette. The mesh's id-stream offset separates meshes.
    // Keep it away from black for readable boundaries.
    uint hash = meshletId + ( parameters.mColorSeed ^ input.mMeshletTriangleIds ) * 0x9e3779b9u;
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16;
    float3 color = float3( hash & 255u, ( hash >> 8 ) & 255u, ( hash >> 16 ) & 255u ) / 255.0f;
    return float4( 0.2f + 0.8f * color, 1.0f );
}
