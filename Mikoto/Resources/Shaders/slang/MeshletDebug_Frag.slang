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

#include "base/DebugColor_Helpers.slang"
#include "base/MeshletDebug_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_PUSH_CONSTANT( MeshletDebugParameters, parameters );

static const float kDarkestLodShade = 0.35;
static const float3 kLodShadeDirection = float3( 0.36, 0.80, 0.48 );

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
    MaterialGraphInputs graphInput = GetSurfaceGraphInputs( graphUV, input.mGraphPosition, normalize( input.mGraphNormal ), input.mGraphColor, ddx( graphUV ), ddy( graphUV ), ddx( input.mGraphPosition ), ddy( input.mGraphPosition ) );
    MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
    
    ApplySurfaceGraphFactors( material, EvaluateMaterialGraph( graphBinding, graphInput, samplers[parameters.mSampler], GraphOpacity ) );
    if ( material.mAlphaMode != AlphaModeOpaque ) {
        int textureIndex = MaterialAlphaTexture( material );
        float alpha = textureIndex == INVALID_TEXTURE_INDEX ? 1.0f : textures[NonUniformResourceIndex( textureIndex )].Sample( samplers[parameters.mSampler], MaterialAlphaUV( material, input.mUv0, input.mUv1 ) ).a;

        if ( MaterialAlphaDiscard( material, MaterialAlpha( material, alpha, input.mVertexAlpha ) ) ) {
            discard;
        }
    }

    if ( parameters.mShowLods != 0 ) {
        // A little of the surface's direction keeps shapes readable.
        float3 normal = normalize( cross( ddx( input.mGraphPosition ), ddy( input.mGraphPosition ) ) );
        float shade = lerp( kDarkestLodShade, 1.0, abs( dot( normal, kLodShadeDirection ) ) );
        return float4( GetLodColor( input.mLod ) * shade, 1.0 );
    }

    // Both paths retain original triangle IDs and execute this same lookup.
    // A faster color path must not be mistaken for faster mesh processing.
    uint64_t meshlets = LoadGeometryScene( parameters.mScene ).mMeshlets;
    uint meshletId = LoadBufferValue<uint>( meshlets, input.mMeshletTriangleIds + primitiveId * sizeof( uint ) );

    // The mesh's id-stream offset separates meshes.
    return float4( GetDebugColor( meshletId + ( parameters.mColorSeed ^ input.mMeshletTriangleIds ) * 0x9e3779b9u ), 1.0f );
}
