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

// Opaque clusters, for the pages of the sun's virtual shadow map.

#include "base/VirtualDraw.slang"
#include "base/ShadowPagesCaster.slang"

MKT_DECLARE_PUSH_CONSTANT( ShadowDrawParams, parameters );

[shader( "mesh" )]
[outputtopology( "triangle" )]
[numthreads( kVirtualDrawThreads, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID, OutputVertices<ShadowPagesVertex, kVirtualMaxVertices> vertices,
    OutputIndices<uint3, kVirtualMaxTriangles> triangles ) {
    uint2 entry;
    bool isDrawn = LoadVirtualDraw( parameters.mInstances, parameters.mPositions, parameters.mCapacity, group, entry );

    GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
    GeometryInstance instance = LoadVirtualDrawInstance( scene, entry );
    uint2 counts = GetVirtualDrawCounts( instance, isDrawn );
    SetMeshOutputCounts( counts.x, counts.y );

    float standOff = LoadVirtualClusterError( scene, instance.mVirtual ) * LoadGeometryInstanceRecord( scene, instance.mSlot ).mScale;

    for ( uint vertex = thread; vertex < counts.x; vertex += kVirtualDrawThreads ) {
        vertices[vertex] = GetShadowPagesVertex( GetOpaqueDirectionalShadowOutput( float4( LoadVirtualPosition( instance.mVirtual, vertex ), 1.0 ), instance, standOff, parameters ), parameters );
    }

    for ( uint triangle = thread; triangle < counts.y; triangle += kVirtualDrawThreads ) {
        triangles[triangle] = LoadVirtualTriangle( instance.mVirtual, triangle );
    }
}
