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

#include "base/MeshletDebug_Helpers.slang"
#include "base/GeometryTask_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( MeshletDebugParameters, parameters );

struct MeshletDebugPrimitive {
    uint mPrimitiveId : SV_PrimitiveID;
};

// One workgroup per meshlet that survived GeometryTask_Amp. Foundation uses the same local
// remap/micro-index pattern.
// https://github.com/lukasino1214/foundation/blob/master/src/graphics/virtual_geometry/tasks/draw_meshlets.slang
// https://gpuopen.com/learn/mesh_shaders/mesh_shaders-from_vertex_shader_to_mesh_shader/
[shader( "mesh" )]
[outputtopology( "triangle" )]
[numthreads( kMeshletGroupSize, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID, in payload GeometryTaskPayload payload,
    OutputVertices<MeshletDebugVertex, kMeshletMaxVertices> vertices,
    OutputIndices<uint3, kMeshletMaxTriangles> triangles,
    OutputPrimitives<MeshletDebugPrimitive, kMeshletMaxTriangles> primitives ) {
    GeometryMeshWork work = GetGeometryMeshWork( parameters.mScene, payload, group.x );
    SetMeshOutputCounts( work.mMeshlet.mVertexCount, work.mMeshlet.mTriangleCount );

    if ( thread < work.mMeshlet.mVertexCount ) {
        vertices[thread] = GetMeshletDebugVertex( parameters, GetGeometryMeshletVertex( work.mInstance, work.mMeshlet, thread ), work.mInstance );
    }

    // Threads stride over triangles independently of vertex emission. Packed local
    // indices address this workgroup's output vertices, not the global arena.
    for ( uint triangle = thread; triangle < work.mMeshlet.mTriangleCount; triangle += kMeshletGroupSize ) {
        MeshletTriangle source = GetGeometryMeshletTriangle( work.mInstance, work.mMeshlet, triangle );
        triangles[triangle] = UnpackGeometryMeshletTriangle( source );

        // The original triangle, so the colour lookup matches the vertex path.
        primitives[triangle].mPrimitiveId = source.mOriginalTriangle;
    }
}
