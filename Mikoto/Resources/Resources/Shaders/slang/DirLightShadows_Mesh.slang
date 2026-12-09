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

// Pull mesh geometry and transform it into the selected shadow-map view. Instance transforms,
// skinning and foliage deformation must agree with the color/depth passes.


#include "base/Animation_Helpers.slang"
#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/ShadowMap_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ShadowDrawParams, parameters );


ShadowVertexOutput GetGeometryVertex( uint vertexIndex, uint instance, Pointer geometry ) {

    MeshGeometryInfo mesh = LoadMeshGeometry( geometry, instance );

    // The workgroup remaps to the original mesh-local vertex streams.

    // Opaque casters need positions and optional skinning only. Reusing the
    // per-instance alpha mode avoids another dependent material-buffer lookup.
    VertexDescription vertex;
    if ( mesh.mAlphaMode != PBR_ALPHA_OPAQUE ) {
        vertex = PullDepthVertex( mesh, parameters.mAttributes, vertexIndex );
    } else {
        vertex = PullPositionVertex( mesh, parameters.mAttributes, vertexIndex );
    }

    float4 worldPosition = ApplySkinningPosition( vertex, mesh, parameters.mSkinning );
    uint recordOffset = parameters.mRecord * sizeof( ShadowRecord );

    float4x4 viewProjection = LoadBufferValue<float4x4>( parameters.mRecords, recordOffset + parameters.mFace * sizeof( float4x4 ) );
    ShadowMetadata metadata = LoadBufferValue<ShadowMetadata>( parameters.mRecords, recordOffset + ShadowMetadataOffset );

    ShadowVertexOutput o;

    o.mPosition = mul( viewProjection, worldPosition );
    o.mMaterialIndex = mesh.mMaterialIndex;
    o.mAlphaMode = mesh.mAlphaMode;
    o.mFaceFlags = mesh.mFaceFlags;
    o.mUv0 = vertex.mUv0;
    o.mUv1 = vertex.mUv1;
    o.mVertexAlpha = vertex.mColor.a;
    o.mWorldPosition = worldPosition.xyz;
    o.mLightPositionRange = metadata.mPositionRange;
    o.mLightType = metadata.mLightType;

    return o;
}

#include "base/GeometryMesh_Helpers.slang"

// Local vertex remaps and packed micro-indices follow Foundation's mesh shader;
// Mikoto keeps its material, camera, skinning, wind and shadow-view calculations.
// https://github.com/lukasino1214/foundation/blob/e59485fd8d89beca76d2677655171bd366d5912e/src/graphics/virtual_geometry/tasks/draw_meshlets.slang
[shader( "mesh" )]
[outputtopology( "triangle" )]
[numthreads( kMeshletGroupSize, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID,
    OutputVertices<ShadowVertexOutput, kMeshletMaxVertices> vertices,
    OutputIndices<uint3, kMeshletMaxTriangles> triangles ) {
    // This push slot points to a draw record for mesh pipelines, and to the
    // geometry array for indexed pipelines. Pixel shaders do not read this slot.
    GeometryMeshDrawRecord record = LoadBufferValue<GeometryMeshDrawRecord>( parameters.mGeometry, 0 );
    GeometryMeshWork work = GetGeometryMeshWork( record, group.x );
    bool visible = true;
    if ( ( record.mFlags & kGeometryMeshLightCullBit ) != 0 ) {
        uint offset = parameters.mRecord * sizeof( ShadowRecord ) + parameters.mFace * sizeof( float4x4 );
        float4x4 viewProjection = LoadBufferValue<float4x4>( parameters.mRecords, offset );
        visible = IsGeometryMeshLightVisible( record, work, viewProjection );
    }

    if ( !visible ) {
        work.mMeshlet.mVertexCount = 0;
        work.mMeshlet.mTriangleCount = 0;
    }

    SetMeshOutputCounts( work.mMeshlet.mVertexCount, work.mMeshlet.mTriangleCount );

    if ( thread < work.mMeshlet.mVertexCount ) {
        uint vertex = GetGeometryMeshVertexIndex( record, work, thread );
        vertices[thread] = GetGeometryVertex( vertex, work.mInstance, record.mGeometry );
    }

    for ( uint triangle = thread; triangle < work.mMeshlet.mTriangleCount; triangle += kMeshletGroupSize ) {
        triangles[triangle] = GetGeometryMeshTriangle( record, work, triangle );
    }
}
