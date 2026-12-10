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

#include "base/ShadowMesh_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ShadowDrawParams, parameters );

groupshared GeometryMeshDrawRecord mDraw;
groupshared GeometryMeshWork mWork;
groupshared MeshGeometryInfo mMesh;
groupshared float4x4 mViewProjection;
groupshared ShadowMetadata mLight;

// Load draw/instance/light state once per group. The mesh-only path retains
// conservative light culling when task shaders are unavailable or disabled.
[shader( "mesh" )]
[outputtopology( "triangle" )]
[numthreads( kMeshletGroupSize, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID,
    OutputVertices<ShadowVertexOutput, kMeshletMaxVertices> vertices,
    OutputIndices<uint3, kMeshletMaxTriangles> triangles ) {
    if ( thread == 0 ) {
        mDraw = LoadBufferValue<GeometryMeshDrawRecord>( parameters.mGeometry, 0 );
        mWork = GetGeometryMeshDrawWork( mDraw, group.x );
        uint offset = parameters.mRecord * sizeof( ShadowRecord );
        mViewProjection = LoadBufferValue<float4x4>( parameters.mRecords, offset + parameters.mFace * sizeof( float4x4 ) );
        if ( IsShadowCasterVisible( mDraw, mWork, mViewProjection ) ) {
            PrepareGeometryMeshlet( mDraw, mWork );
            mMesh = LoadMeshGeometry( mDraw.mGeometry, mWork.mInstance );
            if ( ( ( parameters.mPadding & kShadowIndexedPositionBit ) != 0 && IsPositionOnlyShadow( mMesh ) ) ||
                !IsShadowMeshletVisible( mDraw, mWork, mMesh, mViewProjection ) ) {
                mWork.mMeshlet.mVertexCount = 0;
                mWork.mMeshlet.mTriangleCount = 0;
            }
            mLight = LoadBufferValue<ShadowMetadata>( parameters.mRecords, offset + ShadowMetadataOffset );
        }
    }
    GroupMemoryBarrierWithGroupSync();
    SetMeshOutputCounts( mWork.mMeshlet.mVertexCount, mWork.mMeshlet.mTriangleCount );

    if ( thread < mWork.mMeshlet.mVertexCount ) {
        uint vertex = GetGeometryMeshVertexIndex( mDraw, mWork, thread );
        vertices[thread] = GetShadowVertex( vertex, mMesh, mViewProjection, mLight, parameters );
    }
    for ( uint triangle = thread; triangle < mWork.mMeshlet.mTriangleCount; triangle += kMeshletGroupSize ) {
        triangles[triangle] = GetGeometryMeshTriangle( mDraw, mWork, triangle );
    }
}
