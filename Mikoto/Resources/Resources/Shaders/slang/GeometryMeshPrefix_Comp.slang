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

#include "base/GeometryMesh_Helpers.slang"

struct Parameters {
    Pointer mRecords;
    Pointer mGroups;
    uint mCount;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
groupshared uint mSums[kGeometryMeshCullGroupSize];

// Exclusive scan of contiguous tile ranges. This workgroup handles one draw
// chunk, with at most 1024 tiles, and never requires a cross-workgroup barrier.
[shader( "compute" )]
[numthreads( kGeometryMeshCullGroupSize, 1, 1 )]
void main( uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    uint index = group.x + group.y * kGeometryMeshDispatchLimit;
    if ( index >= parameters.mCount ) {
        return;
    }
    GeometryMeshDrawRecord record = ( ( BufferReference<GeometryMeshDrawRecord> )parameters.mRecords )[index];
    if ( record.mCullingMode != kGeometryMeshCullCompute ) {
        return;
    }
    uint tilesPerLane = ( record.mCullGroupCount + kGeometryMeshCullGroupSize - 1 ) / kGeometryMeshCullGroupSize;
    uint first = min( lane * tilesPerLane, record.mCullGroupCount );
    uint last = min( first + tilesPerLane, record.mCullGroupCount );
    uint sum = 0;
    for ( uint tile = first; tile < last; ++tile ) {
        sum += ( ( BufferReference<GeometryMeshCullGroup> )parameters.mGroups )[record.mCullGroupOffset + tile].mCount;
    }
    mSums[lane] = sum;
    GroupMemoryBarrierWithGroupSync();
    for ( uint offset = 1; offset < kGeometryMeshCullGroupSize; offset <<= 1 ) {
        uint preceding = lane >= offset ? mSums[lane - offset] : 0;
        GroupMemoryBarrierWithGroupSync();
        mSums[lane] += preceding;
        GroupMemoryBarrierWithGroupSync();
    }
    uint prefix = lane == 0 ? 0 : mSums[lane - 1];
    for ( uint tile = first; tile < last; ++tile ) {
        uint tileIndex = record.mCullGroupOffset + tile;
        GeometryMeshCullGroup value = ( ( BufferReference<GeometryMeshCullGroup> )parameters.mGroups )[tileIndex];
        value.mPrefix = prefix;
        prefix += value.mCount;
        StoreBufferValue<GeometryMeshCullGroup>( parameters.mGroups, tileIndex * sizeof( GeometryMeshCullGroup ), value );
    }
    if ( lane == 0 ) {
        StoreBufferValue<uint>( parameters.mRecords, index * sizeof( GeometryMeshDrawRecord ), mSums[kGeometryMeshCullGroupSize - 1] );
    }
}
