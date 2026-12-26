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

// Marks the pages that are drawn this frame, for culling, and finds a rectangle around them: a group per level.

#include "base/Memory_Helpers.slang"
#include "base/ShadowPages.slang"

struct Parameters {
    uint64_t mFrame;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kThreads = 64;
static const uint kWords = kShadowWindowPages / 32;

groupshared uint gWords[kWords];// of the marks being made smaller
groupshared uint gSmaller[kWords / 4];
groupshared uint4 gRectangle;// first and last page

[shader( "compute" )]
[numthreads( kThreads, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID ) {
    ShadowPagesHead head = LoadShadowPages( parameters.mFrame );
    uint level = group.x;
    int2 window = LoadShadowWindow( parameters.mFrame, level );
    uint start = level * kShadowMarkWords;

    if ( thread == 0 ) {
        gRectangle = uint4( kShadowWindowSide, kShadowWindowSide, 0, 0 );
    }

    GroupMemoryBarrierWithGroupSync();

    for ( uint word = thread; word < kWords; word += kThreads ) {
        uint bits = 0;
        for ( uint bit = 0; bit < 32; ++bit ) {
            uint place = word * 32 + bit;
            uint2 inside = uint2( place % kShadowWindowSide, place / kShadowWindowSide );
            uint entry = LoadBufferValue<uint>( head.mTable, GetShadowTableIndex( level, window + int2( inside ) ) * sizeof( uint ) );

            if ( ( entry & kShadowPageDrawnBit ) != 0 ) {
                bits |= 1u << bit;
                InterlockedMin( gRectangle.x, inside.x );
                InterlockedMin( gRectangle.y, inside.y );
                InterlockedMax( gRectangle.z, inside.x );
                InterlockedMax( gRectangle.w, inside.y );
            }
        }

        gWords[word] = bits;
        StoreBufferValue<uint>( head.mDrawn, ( start + word ) * sizeof( uint ), bits );
    }

    GroupMemoryBarrierWithGroupSync();

    // Four marks become one, up to a single one for the whole window.
    for ( uint mark = 1; mark < kShadowMarkLevels; ++mark ) {
        uint side = kShadowWindowSide >> mark;
        uint words = max( side * side / 32, 1u );

        for ( uint word = thread; word < words; word += kThreads ) {
            uint bits = 0;
            for ( uint bit = 0; bit < min( side * side, 32u ); ++bit ) {
                uint place = word * 32 + bit;
                uint2 corner = uint2( place % side, place / side ) * 2;

                for ( uint part = 0; part < 4; ++part ) {
                    uint finer = ( corner.y + part / 2 ) * side * 2 + corner.x + part % 2;
                    bits |= ( ( gWords[finer / 32] >> ( finer % 32 ) ) & 1u ) << bit;
                }
            }

            gSmaller[word] = bits;
            StoreBufferValue<uint>( head.mDrawn, ( start + GetShadowMarkStart( mark ) + word ) * sizeof( uint ), bits );
        }

        GroupMemoryBarrierWithGroupSync();

        for ( uint word = thread; word < words; word += kThreads ) {
            gWords[word] = gSmaller[word];
        }

        GroupMemoryBarrierWithGroupSync();
    }

    if ( thread == 0 ) {
        StoreBufferValue<uint4>( head.mDrawn, GetShadowRectangleOffset( head.mLevels, level ), gRectangle );
    }
}
