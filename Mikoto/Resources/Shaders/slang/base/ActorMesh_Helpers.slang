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

// Meshes of an actor mask ( ActorMaskPass ), from vertices ( ActorMesh_Vert ) or clusters ( ActorClusters_Mesh ), as
// ActorMesh_Frag takes them.

#pragma once

#include "ActorMask_Helpers.slang"
#include "Animation_Helpers.slang"
#include "Base.slang"
#include "Camera_Helpers.slang"
#include "Material_Helpers.slang"
#include "Memory_Helpers.slang"

struct ActorVertexOutput {
    nointerpolation uint mMaterialIndex : TEXCOORD0;
    nointerpolation uint mFaceFlags : TEXCOORD4;
    nointerpolation uint mValue : TEXCOORD5;
    float2 mUv0 : TEXCOORD1;
    float2 mUv1 : TEXCOORD2;
    float mVertexAlpha : TEXCOORD3;
    float3 mGraphNormal : TEXCOORD11;
    float3 mGraphPosition : TEXCOORD12;
    float4 mGraphColor : TEXCOORD13;
    float4 mPosition : SV_Position;
};

ActorVertexOutput GetActorVertex( GeometryInstance mesh, uint vertexIndex, uint value, CameraInfo camera ) {
    VertexDescription vertex = PullCoverageVertex( mesh, vertexIndex );
    float4 world = ApplySkinningPosition( vertex, mesh );

    ActorVertexOutput output;
    output.mPosition = CameraClipPosition( world, camera );
    output.mMaterialIndex = mesh.mMaterialIndex;
    output.mFaceFlags = mesh.mFaceFlags;
    output.mValue = value;
    output.mUv0 = vertex.mUv0;
    output.mUv1 = vertex.mUv1;
    output.mVertexAlpha = vertex.mColor.a;
    output.mGraphPosition = world.xyz;
    output.mGraphColor = vertex.mColor;
    output.mGraphNormal = ( mesh.mFaceFlags & MaterialGraphCoverageAttributesBit ) != 0 ?
        ApplySkinning( vertex, mesh ).mNormal : float3( 0, 1, 0 );
    return output;
}
