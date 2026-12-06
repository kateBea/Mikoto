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
groupshared uint mMasks[2];

// Foundation's compute culler supplies the visibility tests. Mikoto stores a
// mask per tile first so the subsequent prefix/scatter keeps blending order.
// https://github.com/lukasino1214/foundation/blob/e59485fd8d89beca76d2677655171bd366d5912e/src/graphics/virtual_geometry/tasks/cull_meshlets.slang
[shader( "compute" )]
[numthreads( kGeometryMeshCullGroupSize, 1, 1 )]
void main( uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    uint index = group.x + group.y * kGeometryMeshDispatchLimit;
    if ( index >= parameters.mCount ) {
        return;
    }
    GeometryMeshCullGroup tile = ( ( BufferReference<GeometryMeshCullGroup> )parameters.mGroups )[index];
    GeometryMeshDrawRecord record = ( ( BufferReference<GeometryMeshDrawRecord> )parameters.mRecords )[tile.mRecord];
    if ( lane == 0 ) {
        mMasks[0] = 0;
        mMasks[1] = 0;
    }
    GroupMemoryBarrierWithGroupSync();
    bool visible = IsGeometryMeshJobVisible( record, tile.mFirstJob + lane );
    uint4 ballot = WaveActiveBallot( visible );
    if ( WaveIsFirstLane() ) {
        uint firstLane = lane - WaveGetLaneIndex();
        uint ignored;
        InterlockedOr( mMasks[firstLane / 32], ballot.x << ( firstLane % 32 ), ignored );
        if ( WaveGetLaneCount() > 32 ) {
            InterlockedOr( mMasks[1], ballot.y, ignored );
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if ( lane == 0 ) {
        tile.mMaskLow = mMasks[0];
        tile.mMaskHigh = mMasks[1];
        tile.mCount = countbits( tile.mMaskLow ) + countbits( tile.mMaskHigh );
        StoreBufferValue<GeometryMeshCullGroup>( parameters.mGroups, index * sizeof( GeometryMeshCullGroup ), tile );
    }
}
