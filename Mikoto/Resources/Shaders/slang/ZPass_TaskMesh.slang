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

// Evaluate geometry for the opaque depth prepass. Shared instance, skinning and foliage
// transforms keep this depth consistent with later material shading.


#include "base/Animation_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"


struct GeometryVertexOutput {
    nointerpolation uint mMaterialIndex : TEXCOORD0;
    nointerpolation uint mFaceFlags : TEXCOORD4;
    float2 mUv0 : TEXCOORD1;
    float2 mUv1 : TEXCOORD2;
    float mVertexAlpha : TEXCOORD3;
    // Material-graph coverage inputs, matching ZPass_Vert and ZPass_Frag's interface.
    float3 mGraphNormal : TEXCOORD11;
    float3 mGraphPosition : TEXCOORD12;
    float4 mGraphColor : TEXCOORD13;
    float4 mPosition : SV_Position;
};

struct DrawParams {
    Pointer mScene;
    Pointer mInstances;

    Pointer mCameraBda;
    Pointer mMaterialsPtr;
    uint mBasicSamplerID;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );


GeometryVertexOutput GetGeometryVertex( uint vertexIndex, GeometryInstance meshInfo ) {
    GeometryVertexOutput o;

    // The workgroup remaps to the original mesh-local vertex streams.
    VertexDescription vertex = PullCoverageVertex( meshInfo, vertexIndex );

    float4 worldPos = ApplySkinningPosition( vertex, meshInfo );

    BufferReference<CameraInfo> camera = ( BufferReference<CameraInfo> )parameters.mCameraBda;

    // Final position
    o.mPosition = CameraClipPosition( worldPos, camera[0] );

    o.mMaterialIndex = meshInfo.mMaterialIndex;
    // The face flags' low byte, with the instance's decal layers above for the DBuffer pass.
    o.mFaceFlags = meshInfo.mFaceFlags | ( GetGeometryDecalLayers( meshInfo.mFlags ) << kDepthDecalLayerShift );
    o.mUv0 = vertex.mUv0;
    o.mUv1 = vertex.mUv1;
    o.mVertexAlpha = vertex.mColor.a;
    o.mGraphPosition = worldPos.xyz;
    o.mGraphColor = vertex.mColor;
    o.mGraphNormal = ( meshInfo.mFaceFlags & MaterialGraphCoverageAttributesBit ) != 0 ?
        ApplySkinning( vertex, meshInfo ).mNormal : float3( 0, 1, 0 );

    return o;
}
#include "base/GeometryTask_Helpers.slang"

// Meshlet-local vertex remaps and packed micro-indices follow Foundation's mesh shader.
// https://github.com/lukasino1214/foundation/blob/e59485fd8d89beca76d2677655171bd366d5912e/src/graphics/virtual_geometry/tasks/draw_meshlets.slang
[shader( "mesh" )]
[outputtopology( "triangle" )]
[numthreads( kMeshletGroupSize, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID, in payload GeometryTaskPayload payload,
    OutputVertices<GeometryVertexOutput, kMeshletMaxVertices> vertices,
    OutputIndices<uint3, kMeshletMaxTriangles> triangles ) {
    GeometryMeshWork work = GetGeometryMeshWork( parameters.mScene, payload, group.x );
    SetMeshOutputCounts( work.mMeshlet.mVertexCount, work.mMeshlet.mTriangleCount );

    if ( thread < work.mMeshlet.mVertexCount ) {
        vertices[thread] = GetGeometryVertex( GetGeometryMeshletVertex( work.mInstance, work.mMeshlet, thread ), work.mInstance );
    }

    for ( uint triangle = thread; triangle < work.mMeshlet.mTriangleCount; triangle += kMeshletGroupSize ) {
        triangles[triangle] = UnpackGeometryMeshletTriangle( GetGeometryMeshletTriangle( work.mInstance, work.mMeshlet, triangle ) );
    }
}
