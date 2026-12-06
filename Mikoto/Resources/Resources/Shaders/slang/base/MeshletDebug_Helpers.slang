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

#pragma once

#include "Animation_Helpers.slang"
#include "Camera_Helpers.slang"
#include "GeometryDraw_Helpers.slang"
#include "Material_Helpers.slang"
#include "Memory_Helpers.slang"

// Matches MeshRenderData.hh and DebugModule's Parameters. Meshlet offsets are
// resolved after arena growth; the mesh geometry record remains unchanged.
static const uint kMeshletMaxVertices = 64;
static const uint kMeshletMaxTriangles = 124;
static const uint kMeshletGroupSize = 64;
static const uint kMeshletIndexBits = 8;
static const uint kMeshletIndexMask = 255;

struct MeshletDescription {
    uint mVertexOffset;
    uint mTriangleOffset;
    uint mVertexCount;
    uint mTriangleCount;
};

struct MeshletTriangle {
    uint mVertexIndices;
    uint mOriginalTriangle;
};

struct MeshletDebugParameters {
    Pointer mGeometry;
    Pointer mSkinning;
    Pointer mAttributes;
    Pointer mCamera;
    Pointer mMaterials;
    Pointer mMeshlets;
    Pointer mMeshletVertices;
    Pointer mMeshletTriangles;
    Pointer mTriangleMeshletIds;
    Pointer mDrawCommands;
    uint mDrawIndex;
    uint mFirstInstance;
    uint mMeshletOffset;
    uint mInstanceOffset;
    uint mColorSeed;
    uint mSampler;
};

struct MeshletDebugVertex {
    nointerpolation uint mMaterialIndex : TEXCOORD0;
    nointerpolation uint mFaceFlags : TEXCOORD4;
    float2 mUv0 : TEXCOORD1;
    float2 mUv1 : TEXCOORD2;
    float mVertexAlpha : TEXCOORD3;
    float4 mPosition : SV_Position;
};

MeshletDebugVertex GetMeshletDebugVertex( MeshletDebugParameters parameters, uint vertexIndex, uint instanceIndex ) {
    MeshGeometryInfo mesh = LoadMeshGeometry( parameters.mGeometry, instanceIndex );
    VertexDescription vertex = PullDepthVertex( mesh, parameters.mAttributes, vertexIndex );
    float4 worldPosition = ApplySkinningPosition( vertex, mesh, parameters.mSkinning );

    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCamera )[0];
    
    MeshletDebugVertex output;
    output.mPosition = CameraClipPosition( worldPosition, camera );
    output.mMaterialIndex = mesh.mMaterialIndex;
    output.mFaceFlags = mesh.mFaceFlags;
    output.mUv0 = vertex.mUv0;
    output.mUv1 = vertex.mUv1;
    output.mVertexAlpha = vertex.mColor.a;
    return output;
}
