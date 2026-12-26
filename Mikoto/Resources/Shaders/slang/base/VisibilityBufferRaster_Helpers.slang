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

// Shared mesh/fragment interface of the visibility-buffer depth passes. These
// replace ZPass_* when the renderer's visibility buffer is enabled: same depth,
// coverage and sidedness, plus a packed (job, record, triangle) identifier.

#ifndef MIKOTO_VISIBILITY_BUFFER_RASTER_HELPERS
#define MIKOTO_VISIBILITY_BUFFER_RASTER_HELPERS

#include "Animation_Helpers.slang"
#include "Base.slang"
#include "Camera_Helpers.slang"
#include "Material_Helpers.slang"
#include "Memory_Helpers.slang"
#include "VisibilityBuffer_Helpers.slang"

// Matches ZPass DrawParams. Opaque and mask instances arrive through separate class streams,
// so each pipeline draws only its own class and the opaque one keeps early depth testing.
struct VisibilityDrawParams {
    Pointer mScene;
    Pointer mInstances;

    Pointer mCameraBda;
    Pointer mMaterialsPtr;
    uint mBasicSamplerID;
};

struct VisibilityVertexOutput {
    nointerpolation uint mSlot : TEXCOORD0;
    nointerpolation uint mMaterialIndex : TEXCOORD1;
    nointerpolation uint mFaceFlags : TEXCOORD2;
    float2 mUv0 : TEXCOORD3;
    float2 mUv1 : TEXCOORD4;
    float mVertexAlpha : TEXCOORD5;
    float3 mGraphNormal : TEXCOORD6;
    float3 mGraphPosition : TEXCOORD7;
    float4 mGraphColor : TEXCOORD8;
    nointerpolation uint mFirstTriangle : TEXCOORD9;
    float4 mPosition : SV_Position;
};

struct VisibilityPrimitiveOutput {
    uint mTriangle : SV_PrimitiveID;
    // Back faces of single-sided instances, culled here instead of discarded per pixel.
    bool mCulled : SV_CullPrimitive;
};

// The rasterizer's sidedness rule (MaterialBackfaceDiscard), decided per triangle
// in world space so it also holds for vertices behind the camera.
bool IsVisibilityBackfaceCulled( uint faceFlags, float3 world0, float3 world1, float3 world2, float3 eye ) {
    return MaterialBackfaceDiscard( faceFlags, IsVisibilityFrontFacing( world0, world1, world2, eye ) );
}

VisibilityVertexOutput GetVisibilityVertex( uint vertexIndex, GeometryInstance mesh, VisibilityDrawParams draw ) {
    VisibilityVertexOutput output;

    // Opaque meshes only need positions; coverage meshes fetch what their
    // opacity graph reads, exactly as the shadow and depth passes do.
    VertexDescription vertex = mesh.mAlphaMode != AlphaModeOpaque ?
        PullCoverageVertex( mesh, vertexIndex ) :
        PullDepthVertex( mesh, vertexIndex );
    float4 world = ApplySkinningPosition( vertex, mesh );

    const CameraInfo camera = LoadBufferValue<CameraInfo>( draw.mCameraBda, 0 );

    output.mPosition = CameraClipPosition( world, camera );
    output.mSlot = mesh.mSlot;
    output.mFirstTriangle = mesh.mFirstTriangle;
    output.mMaterialIndex = mesh.mMaterialIndex;
    output.mFaceFlags = mesh.mFaceFlags;
    output.mUv0 = vertex.mUv0;
    output.mUv1 = vertex.mUv1;
    output.mVertexAlpha = vertex.mColor.a;
    output.mGraphNormal = ( mesh.mFaceFlags & MaterialGraphCoverageAttributesBit ) != 0 ?
        ApplySkinning( vertex, mesh ).mNormal : float3( 0, 1, 0 );
    output.mGraphPosition = world.xyz;
    output.mGraphColor = vertex.mColor;

    return output;
}

#endif
