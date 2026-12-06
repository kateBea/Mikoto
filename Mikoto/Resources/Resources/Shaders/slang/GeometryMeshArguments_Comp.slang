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
    uint mCount;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( kGeometryMeshArgumentGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mCount ) {
        return;
    }
    uint offset = thread.x * sizeof( GeometryMeshDrawRecord );
    GeometryMeshDrawRecord record = LoadBufferValue<GeometryMeshDrawRecord>( parameters.mRecords, offset );
    // CPU records describe bounded work chunks, not individual Hi-Z draws.
    // Multi-command chunks test their original visibility per job in the GPU
    // visibility/task/mesh stage; no CPU draw loop or visibility readback.
    bool multipleCommands = ( record.mFlags & kGeometryMeshMultiDrawBit ) != 0;
    DrawIndexedIndirectCommand draw = ( ( BufferReference<DrawIndexedIndirectCommand> )record.mDrawCommands )[record.mDrawIndex];
    uint64_t jobCount = uint64_t( draw.mInstanceCount ) * record.mJobsPerInstance;
    uint groups = multipleCommands ? record.mJobCapacity : jobCount > record.mFirstJob ? uint( min( jobCount - record.mFirstJob, uint64_t( record.mJobCapacity ) ) ) : 0;
    StoreBufferValue<uint>( parameters.mRecords, offset + kGeometryMeshDirectArgumentsOffset, groups );
    StoreBufferValue<uint>( parameters.mRecords, offset + kGeometryMeshDirectArgumentsOffset + sizeof( uint ), 1 );
    StoreBufferValue<uint>( parameters.mRecords, offset + kGeometryMeshDirectArgumentsOffset + sizeof( uint ) * 2, 1 );
    // Task parents batch opaque jobs. Ordered materials keep one mesh group per
    // job in the mesh-only fallback: task siblings have no rasterization order.
    uint dispatchGroups = record.mCullingMode == kGeometryMeshCullTask && ( record.mFlags & kGeometryMeshOrderedBit ) == 0 ?
        ( groups + kGeometryMeshTaskGroupSize - 1 ) / kGeometryMeshTaskGroupSize : groups;
    StoreBufferValue<uint>( parameters.mRecords, offset, dispatchGroups );
    StoreBufferValue<uint>( parameters.mRecords, offset + sizeof( uint ), 1 );
    StoreBufferValue<uint>( parameters.mRecords, offset + sizeof( uint ) * 2, 1 );
}
