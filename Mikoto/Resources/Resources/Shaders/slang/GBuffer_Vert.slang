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

// Pull and deform scene geometry, then export world-space surface attributes. This guide pass
// shares geometry evaluation with forward shading so depth and normals line up.

#pragma once

#include "base/Animation_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"

struct VSInput {
    uint mVertexID : SV_VertexID;
    uint mInstanceIndex : SV_InstanceID;
    uint mBaseInstanceIndex : SV_StartInstanceLocation;
};

struct VSOutput {
    float3 mViewPos : TEXCOORD0;
    float3 mWorldPos : TEXCOORD1;
    float3 mNormal : TEXCOORD2;
    float2 mTexCoord0 : TEXCOORD3;
    float2 mTexCoord1 : TEXCOORD4;
    float4 mColor : TEXCOORD5;

    nointerpolation uint mMaterialIndex : TEXCOORD6;
    nointerpolation uint mFaceFlags : TEXCOORD7;
    nointerpolation uint mDrawIdentity : TEXCOORD8;// slot + 1: object-space graph inputs read its placement

    float4 mPosition : SV_Position;
};

struct DrawParams {
    Pointer mScene;
    Pointer mInstances;

    Pointer mMaterialsPtr;
    Pointer mCameraBda;

    uint mBasicSamplerID;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

[shader( "vertex" )]
VSOutput main( VSInput input ) {
    VSOutput o;

    // Prepare vertex data
    uint instanceIndex = input.mBaseInstanceIndex + input.mInstanceIndex;

    // Apply skinning
    GeometryInstance meshInfo = LoadDrawInstance( parameters.mScene, parameters.mInstances, instanceIndex );
    // The indexed draw supplies the mesh-local index; fetching the index again
    // would both index twice and defeat the intended hardware vertex reuse.
    uint vertexIndex = input.mVertexID;
    VertexDescription vertex = PullShadingVertex( meshInfo, vertexIndex );

    // Compute world position
    SkinningResult skinningResult = ApplySkinning( vertex, meshInfo );

    float4 worldPos = skinningResult.mPosition;
    float3 worldNormal = skinningResult.mNormal;

    // Reuse the camera value for all projections in this invocation. Repeated
    // reference indexing can emit duplicate matrix loads before driver optimization.
    const CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCameraBda, 0 );

    o.mTexCoord0 = vertex.mUv0;
    o.mTexCoord1 = vertex.mUv1;
    o.mColor = vertex.mColor;

    o.mWorldPos = worldPos.xyz;
    o.mViewPos = mul( camera.mViewMatrix, worldPos ).xyz;
    o.mNormal = worldNormal;

    o.mMaterialIndex = meshInfo.mMaterialIndex;
    o.mFaceFlags = meshInfo.mFaceFlags;
    o.mDrawIdentity = meshInfo.mSlot + 1;

    o.mPosition = CameraClipPosition( worldPos, camera );

    return o;
}
