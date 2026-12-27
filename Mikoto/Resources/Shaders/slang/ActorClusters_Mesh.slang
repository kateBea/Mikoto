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

// Draws the clusters of chosen actors into an actor mask ( ActorMaskPass ): what VirtualCulling found among the marked
// instances. Pairs with ActorMesh_Frag, whose parameters come first.

#include "base/ActorMesh_Helpers.slang"
#include "base/VirtualDraw.slang"

struct ActorClusterParameters {
    uint64_t mScene;
    uint64_t mClusters;
    uint64_t mCamera;
    uint64_t mMaterials;
    uint mSampler;
    uint mCapacity;
    uint64_t mHead;
    uint64_t mMarks;
    uint mOnlyValue;// 0 for all
};

MKT_DECLARE_PUSH_CONSTANT( ActorClusterParameters, parameters );

[shader( "mesh" )]
[outputtopology( "triangle" )]
[numthreads( kVirtualDrawThreads, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID, OutputVertices<ActorVertexOutput, kVirtualMaxVertices> vertices,
    OutputIndices<uint3, kVirtualMaxTriangles> triangles ) {
    uint2 entry;
    bool isDrawn = LoadVirtualDraw( parameters.mClusters, parameters.mHead, parameters.mCapacity, group, entry );
    uint value = isDrawn ? LoadActorMark( parameters.mMarks, entry.x & kVirtualDrawSlotMask ) : 0;
    if ( value == 0 || ( parameters.mOnlyValue != 0 && value != parameters.mOnlyValue ) ) {
        SetMeshOutputCounts( 0, 0 );
        return;
    }

    GeometryInstance instance = LoadVirtualDrawInstance( LoadGeometryScene( parameters.mScene ), entry );
    uint vertexCount = instance.mVirtual.mCluster.GetVertexCount();
    uint triangleCount = instance.mVirtual.mCluster.GetTriangleCount();
    SetMeshOutputCounts( vertexCount, triangleCount );

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    for ( uint vertex = thread; vertex < vertexCount; vertex += kVirtualDrawThreads ) {
        vertices[vertex] = GetActorVertex( instance, vertex, value, camera );
    }

    for ( uint triangle = thread; triangle < triangleCount; triangle += kVirtualDrawThreads ) {
        triangles[triangle] = LoadVirtualTriangle( instance.mVirtual, triangle );
    }
}
