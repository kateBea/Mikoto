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

MKT_DECLARE_PUSH_CONSTANT( MeshletDebugParameters, parameters );

struct MeshletDebugPrimitive {
    uint mPrimitiveId : SV_PrimitiveID;
};

// One workgroup owns a meshlet of one instance. Foundation uses the same local
// remap/micro-index pattern; Mikoto keeps its existing instance culling and deformation.
// https://github.com/lukasino1214/foundation/blob/master/src/graphics/virtual_geometry/tasks/draw_meshlets.slang
// https://gpuopen.com/learn/mesh_shaders/mesh_shaders-from_vertex_shader_to_mesh_shader/
[shader( "mesh" )]
[outputtopology( "triangle" )]
[numthreads( kMeshletGroupSize, 1, 1 )]
void main( uint threadId : SV_GroupIndex, uint3 groupId : SV_GroupID,
    OutputVertices<MeshletDebugVertex, kMeshletMaxVertices> outputVertices,
    OutputIndices<uint3, kMeshletMaxTriangles> outputTriangles,
    OutputPrimitives<MeshletDebugPrimitive, kMeshletMaxTriangles> outputPrimitives ) {
    uint job = groupId.x;
    if ( parameters.mCullMode == kMeshletCullCompute ) {
        job = ( ( BufferReference<uint> )parameters.mVisibleMeshlets )[kMeshletDispatchHeaderWords + groupId.x];
    }
    uint instanceIndex = parameters.mFirstInstance + job / parameters.mMeshletCount;
    uint meshletId = parameters.mMeshletOffset + job % parameters.mMeshletCount;
    DrawIndexedIndirectCommand draw = ( ( BufferReference<DrawIndexedIndirectCommand> )parameters.mDrawCommands )[parameters.mDrawIndex];
    bool isInstanceVisible = instanceIndex - draw.mFirstInstance < draw.mInstanceCount;
    MeshletDescription meshlet = {};
    if ( isInstanceVisible ) {
        meshlet = ( ( BufferReference<MeshletDescription> )parameters.mMeshlets )[meshletId];
    }

    // D3D12 requires one SetMeshOutputCounts call, even on disjoint branches.
    SetMeshOutputCounts( meshlet.mVertexCount, meshlet.mTriangleCount );

    if ( threadId < meshlet.mVertexCount ) {
        uint vertexIndex = ( ( BufferReference<uint> )parameters.mMeshletVertices )[meshlet.mVertexOffset + threadId];
        outputVertices[threadId] = GetMeshletDebugVertex( parameters, vertexIndex, instanceIndex );
    }

    // Threads stride over triangles independently of vertex emission. Packed
    // local indices address this workgroup's output vertices, not the global arena.
    for ( uint triangle = threadId; triangle < meshlet.mTriangleCount; triangle += kMeshletGroupSize ) {
        MeshletTriangle record = ( ( BufferReference<MeshletTriangle> )parameters.mMeshletTriangles )[meshlet.mTriangleOffset + triangle];
        uint packedIndices = record.mVertexIndices;
        
        outputTriangles[triangle] = uint3( packedIndices & kMeshletIndexMask,
            ( packedIndices >> kMeshletIndexBits ) & kMeshletIndexMask,
            ( packedIndices >> ( kMeshletIndexBits * 2 ) ) & kMeshletIndexMask );

        outputPrimitives[triangle].mPrimitiveId = record.mOriginalTriangle;
    }
}
