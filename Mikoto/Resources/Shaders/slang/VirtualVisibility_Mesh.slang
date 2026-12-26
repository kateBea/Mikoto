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

// Draws the clusters of a list into the visibility buffer. The same vertices and pixels as for other meshes; only the
// triangle's identity names a cluster ( base/VirtualGeometry.slang ).

#include "base/VirtualDraw.slang"
#include "base/VisibilityBufferRaster_Helpers.slang"

// Begins like VisibilityDrawParams, which the pixel shaders read. mInstances is the list.
struct VirtualVisibilityParameters {
    uint64_t mScene;
    uint64_t mInstances;
    uint64_t mCamera;
    uint64_t mMaterials;
    uint mSampler;
    uint mCapacity;
    uint64_t mHead;
};

MKT_DECLARE_PUSH_CONSTANT( VirtualVisibilityParameters, parameters );

groupshared float3 gWorld[kVirtualMaxVertices];

[shader( "mesh" )]
[outputtopology( "triangle" )]
[numthreads( kVirtualDrawThreads, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID, OutputVertices<VisibilityVertexOutput, kVirtualMaxVertices> vertices,
    OutputIndices<uint3, kVirtualMaxTriangles> triangles, OutputPrimitives<VisibilityPrimitiveOutput, kVirtualMaxTriangles> primitives ) {
    uint2 entry;
    if ( !LoadVirtualDraw( parameters.mInstances, parameters.mHead, parameters.mCapacity, group, entry ) ) {
        SetMeshOutputCounts( 0, 0 );
        return;
    }

    GeometryInstance instance = LoadVirtualDrawInstance( LoadGeometryScene( parameters.mScene ), entry );
    uint vertexCount = instance.mVirtual.mCluster.GetVertexCount();
    uint triangleCount = instance.mVirtual.mCluster.GetTriangleCount();
    SetMeshOutputCounts( vertexCount, triangleCount );

    VisibilityDrawParams draw;
    draw.mScene = parameters.mScene;
    draw.mInstances = parameters.mInstances;
    draw.mCameraBda = parameters.mCamera;
    draw.mMaterialsPtr = parameters.mMaterials;
    draw.mBasicSamplerID = parameters.mSampler;

    for ( uint vertex = thread; vertex < vertexCount; vertex += kVirtualDrawThreads ) {
        VisibilityVertexOutput output = GetVisibilityVertex( vertex, instance, draw );
        gWorld[vertex] = output.mGraphPosition;
        vertices[vertex] = output;
    }

    GroupMemoryBarrierWithGroupSync();

    float3 eye = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 ).mViewPosition.xyz;
    for ( uint triangle = thread; triangle < triangleCount; triangle += kVirtualDrawThreads ) {
        uint3 corners = LoadVirtualTriangle( instance.mVirtual, triangle );
        triangles[triangle] = corners;
        primitives[triangle].mTriangle = entry.y | triangle;
        primitives[triangle].mCulled = IsVisibilityBackfaceCulled( instance.mFaceFlags, gWorld[corners.x], gWorld[corners.y], gWorld[corners.z], eye );
    }
}
