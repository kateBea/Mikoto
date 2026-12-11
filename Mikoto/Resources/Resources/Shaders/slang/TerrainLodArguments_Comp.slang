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

// Turns each landscape's patch count into its draw: one fixed patch mesh, one instance per
// patch ( DrawIndirectCommand: vertex count, instance count, first vertex, first instance ).

#include "base/TerrainLod_Helpers.slang"

struct Parameters {
    Pointer mRecords;
    Pointer mCounters;
    Pointer mArguments;
    uint mTerrainCount;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( kTerrainLodGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint terrain = thread.x;

    if ( terrain >= parameters.mTerrainCount ) {
        return;
    }

    TerrainLodRecord record = LoadBufferValue<TerrainLodRecord>( parameters.mRecords, terrain * sizeof( TerrainLodRecord ) );
    uint count = min( LoadBufferValue<uint>( parameters.mCounters, ( kTerrainMaxLevels + 1 + terrain ) * sizeof( uint ) ), record.mPatchCapacity );

    StoreBufferValue<uint4>( parameters.mArguments, terrain * sizeof( uint4 ), uint4( kTerrainPatchVertices, count, 0, 0 ) );
}
