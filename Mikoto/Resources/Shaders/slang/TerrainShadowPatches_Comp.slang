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


// Which of a landscape's patches lie in each of the suns' cascades: one thread per patch of the list that the walk over the
// tree left, seen or not ( TerrainLodSelect_Comp ). The camera's own levels of detail cast the shadows, so that the ground
// never shades itself for being coarser there.

#include "base/ShadowMap_Helpers.slang"
#include "base/TerrainLod_Helpers.slang"

struct Parameters {
    Pointer mRecords;  // TerrainLodRecord
    Pointer mBounds;
    Pointer mGrids;
    Pointer mCounters;
    Pointer mAllPatches;
    Pointer mShadows;  // ShadowRecord
    Pointer mCascades; // uint2 ( record, face ) each
    Pointer mPatches;  // for each cascade, those of every landscape
    Pointer mArguments;// for each cascade, a draw for every landscape
    uint mTerrain;
    uint mTerrainCount;
    uint mCascadeCount;
    uint mPatchCount;  // that a cascade has room for
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( kTerrainLodGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint terrain = parameters.mTerrain;
    TerrainLodRecord record = LoadBufferValue<TerrainLodRecord>( parameters.mRecords, terrain * sizeof( TerrainLodRecord ) );
    uint count = LoadBufferValue<uint>( parameters.mCounters, ( kTerrainMaxLevels + 1 + parameters.mTerrainCount + terrain ) * sizeof( uint ) );
    if ( thread.x >= min( count, record.mPatchCapacity ) ) {
        return;
    }

    uint2 patch = LoadBufferValue<uint2>( parameters.mAllPatches, ( record.mPatchOffset + thread.x ) * sizeof( uint2 ) );
    TerrainGrid grid = LoadTerrainGrid( parameters.mGrids, record.mGrid );
    float3 lower;
    float3 upper;
    TerrainNodeBox( grid, parameters.mBounds, record, patch.y & 0xffu, uint2( patch.x & 0xffffu, patch.x >> 16 ), lower, upper );
    float3 center = 0.5 * ( lower + upper );
    float3 extent = 0.5 * ( upper - lower );

    for ( uint cascade = 0; cascade < parameters.mCascadeCount; ++cascade ) {
        uint2 view = LoadBufferValue<uint2>( parameters.mCascades, cascade * sizeof( uint2 ) );
        float4x4 matrix = LoadBufferValue<float4x4>( parameters.mShadows, view.x * sizeof( ShadowRecord ) + view.y * sizeof( float4x4 ) );

        // Beside the cascade it casts nowhere into it; in front of it, however far, it does.
        float3 place = mul( matrix, float4( center, 1.0 ) ).xyz;
        float3 reach = mul( abs( ( float3x3 )matrix ), extent );
        if ( any( abs( place.xy ) - reach.xy > 1.0 ) || place.z - reach.z > 1.0 ) {
            continue;
        }

        uint slot = InterlockedAddBufferUint( parameters.mArguments, ( cascade * parameters.mTerrainCount + terrain ) * sizeof( uint4 ) + sizeof( uint ), 1u );
        StoreBufferValue<uint2>( parameters.mPatches, ( cascade * parameters.mPatchCount + record.mPatchOffset + slot ) * sizeof( uint2 ), patch );
    }
}
