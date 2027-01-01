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

// Apply material sidedness, cutout coverage and translucent handling before depth is accepted.
// This makes the prepass represent the same visible surfaces as color shading.

#pragma once

#include "base/Animation_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Lighting_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"

struct FSOutput {
    float4 mColor : SV_Target0;
};

struct FSInput {
    nointerpolation uint mMaterialIndex : TEXCOORD0;
    nointerpolation uint mFaceFlags : TEXCOORD4;
    float2 mUv0 : TEXCOORD1;
    float2 mUv1 : TEXCOORD2;
    float mVertexAlpha : TEXCOORD3;
    float3 mGraphNormal : TEXCOORD11;
    float3 mGraphPosition : TEXCOORD12;
    float4 mGraphColor : TEXCOORD13;
    float4 mScreenPos : SV_Position;
};

struct DrawParams {
    Pointer mScene;
    Pointer mInstances;

    Pointer mCameraBda;
    Pointer mMaterialsPtr;
    uint mBasicSamplerID;
};

MKT_DECLARE_STRUCTURED_SRV buffers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

[shader( "fragment" )]
FSOutput main( FSInput input, bool frontFacing : SV_IsFrontFace ) {
    FSOutput o;
    if ( MaterialBackfaceDiscard( input.mFaceFlags, frontFacing ) || IsFadedAway( input.mFaceFlags, input.mScreenPos.xy ) ) {
        discard;
    }

    MaterialParameters material = LoadMaterial( parameters.mMaterialsPtr, input.mMaterialIndex );

    // Opaque materials never reject coverage, so only masked and blended ones
    // evaluate the graph's opacity and fetch alpha. Include only the fully opaque
    // coverage of BLEND materials: fractional coverage must not hide surfaces
    // behind glass in the later blend pass.
    if ( material.mAlphaMode == AlphaModeMask || material.mAlphaMode == AlphaModeBlend ) {
        float2 graphUV = input.mUv0 * material.mUvTransform.xy + material.mUvTransform.zw;
        MaterialGraphInputs graphInput = GetSurfaceGraphInputs( graphUV, input.mGraphPosition,
            normalize( input.mGraphNormal ), input.mGraphColor,
            ddx( graphUV ), ddy( graphUV ), ddx( input.mGraphPosition ), ddy( input.mGraphPosition ) );
        SetMaterialGraphView( graphInput, LoadBufferValue<CameraInfo>( parameters.mCameraBda, 0 ) );
        MaterialGraphBinding graphBinding = LoadMaterialGraph( material );
        ApplySurfaceGraphFactors( material, EvaluateMaterialGraph( graphBinding, graphInput,
            samplers[parameters.mBasicSamplerID], GraphOpacity ) );

        int textureIndex = MaterialAlphaTexture( material );

        float alpha = textureIndex == INVALID_TEXTURE_INDEX
                              ? 1.0f
                              : textures[NonUniformResourceIndex( textureIndex )]
                                        .Sample( samplers[parameters.mBasicSamplerID],
                                                 MaterialAlphaUV( material, input.mUv0, input.mUv1 ) )
                                        .a;

        if ( MaterialSurfaceDiscard( material, MaterialAlpha( material, alpha, input.mVertexAlpha ), false ) ) {
            discard;
        }
    }

    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCameraBda )[0];

    // Linear depth visualization
    float depth = LinearDepth( input.mScreenPos.z, camera.mPlanes.xy );

    // Alpha carries the decal layers ( DecalBuffer_Comp ).
    o.mColor = GetDepthViewColor( depth, camera.mPlanes.xy );

    return o;
}
