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

// Blended meshes in the order-independent transparency grid ( TransparencyModule; base/
// Transparency_Helpers ), after ZPass_Vert. Only the fragments the transparent pass would shade
// take part: the material's alpha decides, as in PBR_Shading_Frag, and alpha-one pixels stay
// with the opaque pass. Early depth testing keeps fragments behind opaque surfaces out. Surfaces
// drawn after depth of field blend by themselves, outside the grid.
//
// - Occupancy stage: marks the fragment's virtual depth slice.
// - Splat stage: adds its extinction -ln( 1 - alpha ), filtered by the base colour when the grid
//   is coloured, to its voxel.

#include "base/Camera_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Transparency_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;

struct FSInput {
    nointerpolation uint mMaterialIndex : TEXCOORD0;
    nointerpolation uint mFaceFlags : TEXCOORD4;
    float2 mUv0 : TEXCOORD1;
    float2 mUv1 : TEXCOORD2;
    float mVertexAlpha : TEXCOORD3;
    float3 mGraphNormal : TEXCOORD11;
    float3 mGraphPosition : TEXCOORD12;
    float4 mGraphColor : TEXCOORD13;
    float4 mPosition : SV_Position;
};

// ZPass_Vert's DrawParams, then the stage.
struct DrawParams {
    Pointer mScene;
    Pointer mInstances;

    Pointer mCameraBda;
    Pointer mMaterialsPtr;
    uint mBasicSamplerID;
    uint mStage;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

[shader( "fragment" )]
[earlydepthstencil]
void main( FSInput input, bool frontFacing : SV_IsFrontFace ) {
    if ( MaterialBackfaceDiscard( input.mFaceFlags, frontFacing ) ) {
        discard;
    }

    MaterialParameters material = LoadMaterial( parameters.mMaterialsPtr, input.mMaterialIndex );

    if ( MaterialDrawnAfterDepthOfField( material ) ) {
        discard;
    }

    float2 graphUV = input.mUv0 * material.mUvTransform.xy + material.mUvTransform.zw;
    MaterialGraphInputs graphInput = GetSurfaceGraphInputs( graphUV, input.mGraphPosition,
        normalize( input.mGraphNormal ), input.mGraphColor,
        ddx( graphUV ), ddy( graphUV ), ddx( input.mGraphPosition ), ddy( input.mGraphPosition ) );
    SetMaterialGraphView( graphInput, LoadBufferValue<CameraInfo>( parameters.mCameraBda, 0 ) );
    MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
    ApplySurfaceGraphFactors( material, EvaluateMaterialGraph( graphBinding, graphInput,
        samplers[parameters.mBasicSamplerID], GraphOpacity ) );

    int textureIndex = MaterialAlphaTexture( material );
    float4 texel = textureIndex == INVALID_TEXTURE_INDEX
        ? float4( 1.0 )
        : textures[NonUniformResourceIndex( textureIndex )].Sample( samplers[parameters.mBasicSamplerID],
              MaterialAlphaUV( material, input.mUv0, input.mUv1 ) );
    float alpha = MaterialAlpha( material, texel.a, input.mVertexAlpha );

    if ( MaterialSurfaceDiscard( material, alpha, true ) ) {
        discard;
    }

    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCameraBda )[0];
    TransparencyFrame frame = LoadTransparencyFrame( camera.mTransparency );
    float depth = -mul( camera.mViewMatrix, float4( input.mGraphPosition, 1.0 ) ).z;

    if ( parameters.mStage == kTransparencyStageOccupancy ) {
        TransparencyMarkOccupied( frame, depth );
        return;
    }

    float3 filter = frame.mChannels > 1 ? material.mBaseColorWeight.rgb * GetMaterialMapColor( material, MaterialMapBaseColor, texel.rgb ) : float3( 0.0 );
    TransparencySplat( frame, input.mPosition.xy, depth, TransparencyExtinction( alpha, filter ) );
}
