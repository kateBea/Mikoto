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

// Goes through the pages of the pool: which stay, which have to be drawn again, and which can hold something else.

#include "base/Memory_Helpers.slang"
#include "base/ShadowPages.slang"

struct Parameters {
    uint64_t mFrame;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// So that nothing stays wrong for long, such as a caster whose finer triangles arrived later, a block of pages is drawn
// again each frame: all of them every few seconds.
static const uint kBlockSide = 32;
static const uint kBlocksPerLevel = ( kShadowWindowSide / kBlockSide ) * ( kShadowWindowSide / kBlockSide );

void Push( ShadowPagesHead head, uint list, uint count, uint page ) {
    uint place = InterlockedAddBufferUint( head.mCounts, count * sizeof( uint ), 1u );
    StoreBufferValue<uint>( head.mLists, ( list * head.mPoolPages + place ) * sizeof( uint ), page );
}

bool IsStale( ShadowPagesHead head, uint level, uint2 inside ) {
    if ( ( head.mFlags & kShadowPagesStaleBit ) != 0 ) {
        return true;
    }

    for ( uint mark = 0; mark < kShadowMarkLevels; ++mark ) {
        if ( IsShadowMarked( head.mStale, level, mark, inside >> mark ) ) {
            return true;
        }
    }

    return false;
}

bool IsRefreshed( ShadowPagesHead head, uint level, uint2 inside ) {
    uint block = head.mFrame % ( head.mLevels * kBlocksPerLevel );
    uint2 own = inside / kBlockSide;
    return block / kBlocksPerLevel == level && block % kBlocksPerLevel == own.y * ( kShadowWindowSide / kBlockSide ) + own.x;
}

[shader( "compute" )]
[numthreads( 64, 1, 1 )]
void main( uint place : SV_DispatchThreadID ) {
    ShadowPagesHead head = LoadShadowPages( parameters.mFrame );
    if ( place >= head.mPoolPages ) {
        return;
    }

    uint4 owner = LoadRWBufferValue<uint4>( head.mOwners, place * sizeof( uint4 ) );
    if ( owner.x == 0 ) {
        Push( head, 0, kShadowCountFree, place );
        return;
    }

    uint index = owner.x - 1;
    uint level = index / kShadowWindowPages;
    int2 page = int2( owner.yz );
    int2 window = LoadShadowWindow( parameters.mFrame, level );
    bool isInside = IsInShadowWindow( page, window );
    bool isWanted = isInside && LoadBufferValue<uint>( head.mWanted, index * sizeof( uint ) ) != 0;
    bool isStale = isInside && IsStale( head, level, uint2( page - window ) );

    if ( !isInside || ( isStale && !isWanted ) ) {
        StoreBufferValue<uint>( head.mTable, index * sizeof( uint ), 0u );
        StoreBufferValue<uint4>( head.mOwners, place * sizeof( uint4 ), uint4( 0 ) );
        Push( head, 0, kShadowCountFree, place );
        return;
    }

    bool isDrawn = isWanted && ( isStale || IsRefreshed( head, level, uint2( page - window ) ) );
    StoreBufferValue<uint>( head.mTable, index * sizeof( uint ), kShadowPageHereBit | place | ( isDrawn ? kShadowPageDrawnBit : 0u ) );

    if ( isWanted ) {
        InterlockedAddBufferUint( head.mCounts, kShadowCountWanted * sizeof( uint ), 1u );
    }
    else {
        Push( head, 1, kShadowCountSpare, place );
    }

    if ( isDrawn ) {
        Push( head, 2, kShadowCountDrawn, place );
    }
}
