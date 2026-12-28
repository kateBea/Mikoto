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

// What the shading passes hand from a vertex to its pixels ( FSInput in base/PbrShading.slang ): the mesh's vertex, skinned and
// placed in the world.

#pragma once

#include "Animation_Helpers.slang"
#include "Camera_Helpers.slang"
#include "Geometry_Helpers.slang"

struct VSOutput {
    float3 mFragmentViewPos : TEXCOORD0;
    float3 mFragmentWorldPos : TEXCOORD1;
    float3 mNormal : NORMAL;
    float2 mTexCoord0 : TEXCOORD3;
    float2 mTexCoord1 : TEXCOORD4;
    float4 mColor : TEXCOORD5;

    nointerpolation uint mMaterialIndex : TEXCOORD6;
    nointerpolation uint mFaceFlags : TEXCOORD7;
    nointerpolation uint mDrawIdentity : TEXCOORD8;

    float4 mPositionH : SV_Position;
};

VSOutput MakeShadingVertex( GeometryInstance meshInfo, uint vertexIndex, CameraInfo camera ) {
    VSOutput o;
    VertexDescription vertex = PullShadingVertex( meshInfo, vertexIndex );

    // Compute world position
    SkinningResult skinningResult = ApplySkinning( vertex, meshInfo );

    float4 worldPos = skinningResult.mPosition;
    float3 worldNormal = skinningResult.mNormal;

    o.mTexCoord0 = vertex.mUv0;
    o.mTexCoord1 = vertex.mUv1;
    o.mColor = vertex.mColor;

    o.mFragmentWorldPos = worldPos.xyz;
    o.mFragmentViewPos = mul( camera.mViewMatrix, worldPos ).xyz;
    o.mNormal = worldNormal;

    o.mDrawIdentity = meshInfo.mSlot + 1;
    o.mMaterialIndex = meshInfo.mMaterialIndex;
    o.mFaceFlags = meshInfo.mFaceFlags;

    // Mesh decals are pulled toward the eye in depth so they win against the surface they lie on.
    o.mPositionH = ( meshInfo.mFlags & kGeometryDecalMeshBit ) != 0 ? CameraClipPositionTowardEye( worldPos, camera, kMeshDecalRelativePull, kMeshDecalMinimumPull )
                                                                   : CameraClipPosition( worldPos, camera );
    return o;
}
