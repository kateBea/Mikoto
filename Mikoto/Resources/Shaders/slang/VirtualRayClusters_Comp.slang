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


// Unpacks clusters for the graphics card to build ray-tracing structures from ( VirtualRayGeometry ). A group per
// cluster writes the positions and then the corners, a byte each:
//
//   [ float3 x kVirtualMaxVertices ][ 3 bytes x kVirtualMaxTriangles ]

#include "base/Geometry_Helpers.slang"
#include "base/VirtualGeometry.slang"

struct RayClusterJob {
    uint mMesh;
    uint mGroup;
    uint mCluster;
    uint mPadding;
};

struct RayClusterParameters {
    uint64_t mScene;
    uint64_t mJobs;
    uint64_t mCorners;
};

MKT_DECLARE_PUSH_CONSTANT( RayClusterParameters, parameters );

static const uint kThreads = 64;
static const uint kCornerOffset = kVirtualMaxVertices * sizeof( float3 );
static const uint kCornerWords = ( kVirtualMaxTriangles * 3 ) / 4;
static const uint kUnpackedBytes = kCornerOffset + kCornerWords * 4;

[shader( "compute" )]
[numthreads( kThreads, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID ) {
    RayClusterJob job = LoadBufferValue<RayClusterJob>( parameters.mJobs, group.x * sizeof( RayClusterJob ) );
    VirtualClusterView view = LoadVirtualClusterView( LoadGeometryScene( parameters.mScene ), job.mMesh, job.mGroup, job.mCluster );
    uint64_t target = parameters.mCorners + uint64_t( group.x ) * kUnpackedBytes;

    for ( uint vertex = thread; vertex < view.mCluster.GetVertexCount(); vertex += kThreads ) {
        float3 position = LoadVirtualPosition( view, vertex );
        uint place = vertex * sizeof( float3 );
        StoreBufferValue<uint>( target, place, asuint( position.x ) );
        StoreBufferValue<uint>( target, place + 4, asuint( position.y ) );
        StoreBufferValue<uint>( target, place + 8, asuint( position.z ) );
    }

    // Four triangles fill three words.
    uint quads = ( view.mCluster.GetTriangleCount() + 3 ) / 4;
    for ( uint quad = thread; quad < quads; quad += kThreads ) {
        uint3 words = 0;

        for ( uint corner = 0; corner < 12; ++corner ) {
            uint triangle = quad * 4 + corner / 3;
            uint index = triangle < view.mCluster.GetTriangleCount() ? LoadVirtualTriangle( view, triangle )[corner % 3] : 0;
            words[corner / 4] |= index << ( corner % 4 * 8 );
        }

        for ( uint word = 0; word < 3; ++word ) {
            StoreBufferValue<uint>( target, kCornerOffset + ( quad * 3 + word ) * 4, words[word] );
        }
    }
}
