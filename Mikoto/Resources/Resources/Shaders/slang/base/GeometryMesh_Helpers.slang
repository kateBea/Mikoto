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

#ifndef MIKOTO_GEOMETRY_MESH_HELPERS
#define MIKOTO_GEOMETRY_MESH_HELPERS

#include "GeometryDraw_Helpers.slang"
#include "Memory_Helpers.slang"
#include "MeshletGeometry_Helpers.slang"
#include "MeshletVisibility_Helpers.slang"

// GeometryMeshDrawRecord in GeometryMeshDraws.hh. Geometry pointers stay in
// this record so the PBR push layout can remain within the device's 128 bytes.
struct GeometryMeshDrawRecord {
    uint mGroupsX;
    uint mGroupsY;
    uint mGroupsZ;
    uint mDrawIndex;
    uint64_t mFirstJob;
    uint mJobsPerInstance;
    uint mJobCapacity;
    uint mTriangleStride;
    uint mCullingMode;
    Pointer mGeometry;
    Pointer mIndices;
    Pointer mMeshlets;
    Pointer mMeshletVertices;
    Pointer mMeshletTriangles;
    Pointer mDrawCommands;
    Pointer mCullFrame;
    Pointer mVisibleJobs;
    uint mCullGroupOffset;
    uint mCullGroupCount;
    uint mDirectGroupsX;
    uint mDirectGroupsY;
    uint mDirectGroupsZ;
    uint mFlags;
};

static const uint kGeometryMeshOrderedBit = 1;
static const uint kGeometryMeshLightCullBit = 2;
static const uint kGeometryMeshMultiDrawBit = 4;
static const uint kGeometryMeshOrderedTriangles = 21;// 63 output vertices fit a 64-vertex mesh workgroup.
static const uint kGeometryMeshArgumentGroupSize = 64;
static const uint kGeometryMeshCullGroupSize = 64;
static const uint kGeometryMeshDispatchLimit = 65535;
static const uint kGeometryMeshTaskGroupSize = 32;
static const uint kGeometryMeshCullCompute = 1;
static const uint kGeometryMeshCullTask = 2;
// Native direct counts follow the two 64-bit addresses and two scratch indices.
static const uint kGeometryMeshDirectArgumentsOffset = 112;

struct GeometryMeshCullGroup {
    uint mRecord;
    uint mFirstJob;
    uint mMaskLow;
    uint mMaskHigh;
    uint mCount;
    uint mPrefix;
};

struct GeometryMeshTaskPayload {
    uint mJobs[kGeometryMeshTaskGroupSize];
};


struct GeometryMeshWork {
    DrawIndexedIndirectCommand mDraw;
    MeshletDescription mMeshlet;
    uint mInstance;
    uint mPart;
};

GeometryMeshWork GetGeometryMeshWork( GeometryMeshDrawRecord record, uint group ) {
    GeometryMeshWork work = {};
    uint localJob = record.mCullingMode == kGeometryMeshCullCompute ?
        ( ( BufferReference<uint> )record.mVisibleJobs )[group] : group;
    uint64_t job = record.mFirstJob + localJob;
    bool multipleCommands = ( record.mFlags & kGeometryMeshMultiDrawBit ) != 0;
    uint instance = uint( job / record.mJobsPerInstance );
    uint drawIndex = record.mDrawIndex + ( multipleCommands ? instance : 0 );
    work.mDraw = ( ( BufferReference<DrawIndexedIndirectCommand> )record.mDrawCommands )[drawIndex];
    work.mInstance = work.mDraw.mFirstInstance + ( multipleCommands ? 0 : instance );
    work.mPart = uint( job % record.mJobsPerInstance );
    // Batching preserves each source command's GPU visibility. A rejected job
    // emits no vertices even on direct/shadow paths which bypass compaction.
    if ( work.mDraw.mInstanceCount == 0 ) {
        return work;
    }
    if ( record.mTriangleStride == 0 ) {
        // Non-meshlet fallback for an incomplete triangle-list index stream.
        // Ordinary blended meshes use the import-time ordered meshlet stream
        // instead, with shared vertex remaps and one packed uint per triangle.
        // https://docs.vulkan.org/spec/latest/chapters/meshes.html#meshes-ordering
        // https://microsoft.github.io/DirectX-Specs/d3d/MeshShader.html#rasterization-order
        uint firstTriangle = work.mPart * kGeometryMeshOrderedTriangles;
        work.mMeshlet.mTriangleCount = min( kGeometryMeshOrderedTriangles, work.mDraw.mIndexCount / 3 - firstTriangle );
        work.mMeshlet.mVertexCount = work.mMeshlet.mTriangleCount * 3;
    }
    else {
        work.mMeshlet = ( ( BufferReference<MeshletDescription> )record.mMeshlets )[work.mPart];
    }
    return work;
}

uint GetGeometryMeshVertexIndex( GeometryMeshDrawRecord record, GeometryMeshWork work, uint vertex ) {
    if ( record.mTriangleStride == 0 ) {
        uint index = work.mDraw.mFirstIndex + work.mPart * kGeometryMeshOrderedTriangles * 3 + vertex;
        return ( ( BufferReference<uint> )record.mIndices )[index];
    }
    return ( ( BufferReference<uint> )record.mMeshletVertices )[work.mMeshlet.mVertexOffset + vertex];
}

uint3 GetGeometryMeshTriangle( GeometryMeshDrawRecord record, GeometryMeshWork work, uint triangle ) {
    if ( record.mTriangleStride == 0 ) {
        uint firstVertex = triangle * 3;
        return uint3( firstVertex, firstVertex + 1, firstVertex + 2 );
    }
    uint packedIndices = LoadBufferValue<uint>( record.mMeshletTriangles, ( work.mMeshlet.mTriangleOffset + triangle ) * record.mTriangleStride );
    return uint3( packedIndices & kMeshletIndexMask,
        ( packedIndices >> kMeshletIndexBits ) & kMeshletIndexMask,
        ( packedIndices >> ( kMeshletIndexBits * 2 ) ) & kMeshletIndexMask );
}

bool IsGeometryMeshWorkVisible( GeometryMeshDrawRecord record, GeometryMeshWork work ) {
    if ( work.mDraw.mInstanceCount == 0 ) {
        return false;
    }
    if ( record.mTriangleStride == 0 || record.mCullFrame == 0 ) {
        return true;
    }
    MeshGeometryInfo mesh = LoadMeshGeometry( record.mGeometry, work.mInstance );
    MeshletCullFrame frame = LoadBufferValue<MeshletCullFrame>( record.mCullFrame, 0 );
    return IsMeshletVisible( mesh, work.mMeshlet, frame );
}

bool IsGeometryMeshJobVisible( GeometryMeshDrawRecord record, uint job ) {
    if ( job >= record.mDirectGroupsX ) {
        return false;
    }
    record.mCullingMode = 0;
    GeometryMeshWork work = GetGeometryMeshWork( record, job );
    return IsGeometryMeshWorkVisible( record, work );
}

bool IsGeometryMeshLightVisible( GeometryMeshDrawRecord record, GeometryMeshWork work, float4x4 viewProjection ) {
    if ( work.mDraw.mInstanceCount == 0 ) {
        return false;
    }

    if ( record.mTriangleStride == 0 ) {
        return true;
    }

    MeshGeometryInfo mesh = LoadMeshGeometry( record.mGeometry, work.mInstance );
    if ( !CanCullMeshlet( mesh ) ) {
        return true;
    }

    // Shadow visibility is evaluated in this light/face/cascade. Camera Hi-Z
    // cannot reject a caster which can shadow something inside the camera view.
    OcclusionBounds bounds = GetMeshletBounds( mesh, work.mMeshlet );
    
    // Slang indexes matrix rows; unlike GLM column indexing on the CPU,
    // extracting clip planes here must not transpose the view-projection.
    float4x4 rows = viewProjection;
    return IsMeshletInsidePlane( bounds, rows[3] + rows[0] ) && IsMeshletInsidePlane( bounds, rows[3] - rows[0] ) &&
        IsMeshletInsidePlane( bounds, rows[3] + rows[1] ) && IsMeshletInsidePlane( bounds, rows[3] - rows[1] ) &&
        IsMeshletInsidePlane( bounds, rows[2] ) && IsMeshletInsidePlane( bounds, rows[3] - rows[2] );
}

#endif
