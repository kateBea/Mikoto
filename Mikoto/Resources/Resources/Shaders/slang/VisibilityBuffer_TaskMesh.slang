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

// Visibility-buffer depth pass behind GeometryTask_Amp. Same geometry as ZPass_TaskMesh; each
// vertex also carries the instance slot and each primitive its mesh triangle, which
// VisibilityBuffer_Frag packs into the visibility target.

#include "base/VisibilityBufferRaster_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( VisibilityDrawParams, parameters );

#include "base/GeometryTask_Helpers.slang"

// World positions of this meshlet's vertices, for per-triangle back-face culling.
groupshared float3 gVisibilityWorld[kMeshletMaxVertices];

[shader( "mesh" )]
[outputtopology( "triangle" )]
[numthreads( kMeshletGroupSize, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID, in payload GeometryTaskPayload payload,
    OutputVertices<VisibilityVertexOutput, kMeshletMaxVertices> vertices,
    OutputIndices<uint3, kMeshletMaxTriangles> triangles,
    OutputPrimitives<VisibilityPrimitiveOutput, kMeshletMaxTriangles> primitives ) {
    GeometryMeshWork work = GetGeometryMeshWork( parameters.mScene, payload, group.x );
    SetMeshOutputCounts( work.mMeshlet.mVertexCount, work.mMeshlet.mTriangleCount );

    if ( thread < work.mMeshlet.mVertexCount ) {
        VisibilityVertexOutput output = GetVisibilityVertex( GetGeometryMeshletVertex( work.mInstance, work.mMeshlet, thread ), work.mInstance, parameters );
        gVisibilityWorld[thread] = output.mGraphPosition;
        vertices[thread] = output;
    }

    GroupMemoryBarrierWithGroupSync();

    const CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCameraBda, 0 );

    // The primitive ID is the triangle's index in the mesh, as on the vertex path.
    for ( uint triangle = thread; triangle < work.mMeshlet.mTriangleCount; triangle += kMeshletGroupSize ) {
        MeshletTriangle source = GetGeometryMeshletTriangle( work.mInstance, work.mMeshlet, triangle );
        uint3 indices = UnpackGeometryMeshletTriangle( source );
        triangles[triangle] = indices;
        primitives[triangle].mTriangle = source.mOriginalTriangle;
        primitives[triangle].mCulled = IsVisibilityBackfaceCulled( work.mInstance.mFaceFlags,
            gVisibilityWorld[indices.x], gVisibilityWorld[indices.y], gVisibilityWorld[indices.z], camera.mViewPosition.xyz );
    }
}
