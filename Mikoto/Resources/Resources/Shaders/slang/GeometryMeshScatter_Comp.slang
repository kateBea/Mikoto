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

[shader( "compute" )]
[numthreads( kGeometryMeshCullGroupSize, 1, 1 )]
void main( uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    uint index = group.x + group.y * kGeometryMeshDispatchLimit;
    if ( index >= parameters.mCount ) {
        return;
    }
    GeometryMeshCullGroup tile = ( ( BufferReference<GeometryMeshCullGroup> )parameters.mGroups )[index];
    uint mask = lane < 32 ? tile.mMaskLow : tile.mMaskHigh;
    uint bit = lane % 32;
    if ( ( mask & ( 1u << bit ) ) == 0 ) {
        return;
    }
    uint prefix = countbits( mask & ( ( 1u << bit ) - 1 ) );
    if ( lane >= 32 ) {
        prefix += countbits( tile.mMaskLow );
    }
    GeometryMeshDrawRecord record = ( ( BufferReference<GeometryMeshDrawRecord> )parameters.mRecords )[tile.mRecord];
    // Tile and lane prefixes retain the original instance/meshlet order. No
    // unordered atomic append is allowed on the alpha-blended stream.
    StoreBufferValue<uint>( record.mVisibleJobs, ( tile.mPrefix + prefix ) * sizeof( uint ), tile.mFirstJob + lane );
}
