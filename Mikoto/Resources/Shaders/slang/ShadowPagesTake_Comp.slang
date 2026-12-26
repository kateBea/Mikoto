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

// Gives each page that the picture wants and that isn't there a place in the pool: a free one, or one that nobody wants now.

#include "base/Memory_Helpers.slang"
#include "base/ShadowPages.slang"

struct Parameters {
    uint64_t mFrame;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void main( uint index : SV_DispatchThreadID ) {
    ShadowPagesHead head = LoadShadowPages( parameters.mFrame );
    if ( index >= head.mLevels * kShadowWindowPages || LoadBufferValue<uint>( head.mWanted, index * sizeof( uint ) ) == 0 ||
         ( LoadRWBufferValue<uint>( head.mTable, index * sizeof( uint ) ) & kShadowPageHereBit ) != 0 ) {
        return;
    }

    InterlockedAddBufferUint( head.mCounts, kShadowCountWanted * sizeof( uint ), 1u );
    uint free = LoadRWBufferValue<uint>( head.mCounts, kShadowCountFree * sizeof( uint ) );
    uint spare = LoadRWBufferValue<uint>( head.mCounts, kShadowCountSpare * sizeof( uint ) );
    uint taken = InterlockedAddBufferUint( head.mCounts, kShadowCountTaken * sizeof( uint ), 1u );
    if ( taken >= free + spare ) {
        return;
    }

    uint place = LoadRWBufferValue<uint>( head.mLists, ( taken < free ? taken : head.mPoolPages + taken - free ) * sizeof( uint ) );
    uint last = LoadRWBufferValue<uint>( head.mOwners, place * sizeof( uint4 ) );
    if ( last != 0 ) {
        StoreBufferValue<uint>( head.mTable, ( last - 1 ) * sizeof( uint ), 0u );
    }

    // Which page of the world lies at this place of the ring.
    uint level = index / kShadowWindowPages;
    int2 window = LoadShadowWindow( parameters.mFrame, level );
    uint2 ring = uint2( index % kShadowWindowSide, ( index / kShadowWindowSide ) % kShadowWindowSide );
    int2 page = window + int2( ( ring - uint2( window ) ) & ( kShadowWindowSide - 1 ) );

    StoreBufferValue<uint4>( head.mOwners, place * sizeof( uint4 ), uint4( index + 1, uint2( page ), 0 ) );
    StoreBufferValue<uint>( head.mTable, index * sizeof( uint ), kShadowPageHereBit | kShadowPageDrawnBit | place );
    uint drawn = InterlockedAddBufferUint( head.mCounts, kShadowCountDrawn * sizeof( uint ), 1u );
    StoreBufferValue<uint>( head.mLists, ( 2 * head.mPoolPages + drawn ) * sizeof( uint ), place );
}
