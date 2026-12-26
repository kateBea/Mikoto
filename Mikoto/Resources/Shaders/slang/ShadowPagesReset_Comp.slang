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

// Starts a frame of the sun's virtual shadow map: nothing is wanted yet, except what the air needs.

#include "base/Memory_Helpers.slang"
#include "base/ShadowPages.slang"

struct Parameters {
    uint64_t mFrame;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kThreads = 64;

[shader( "compute" )]
[numthreads( kThreads, 1, 1 )]
void main( uint thread : SV_DispatchThreadID ) {
    ShadowPagesHead head = LoadShadowPages( parameters.mFrame );
    bool isReset = ( head.mFlags & kShadowPagesResetBit ) != 0;

    if ( thread < head.mLevels * kShadowWindowPages ) {
        // The middle of the coarse levels is always there. The table is a ring, so where that is moves with the window.
        uint level = thread / kShadowWindowPages;
        int2 window = LoadShadowWindow( parameters.mFrame, level );
        uint2 place = uint2( thread % kShadowWindowSide, ( thread / kShadowWindowSide ) % kShadowWindowSide );
        uint2 inside = ( place - uint2( window ) ) & ( kShadowWindowSide - 1 );
        uint first = ( kShadowWindowSide - kShadowCoarsePages ) / 2;
        bool isMiddle = all( inside >= first ) && all( inside < first + kShadowCoarsePages );
        StoreBufferValue<uint>( head.mWanted, thread * sizeof( uint ), level >= kShadowCoarseLevel && isMiddle ? 1u : 0u );

        if ( isReset ) {
            StoreBufferValue<uint>( head.mTable, thread * sizeof( uint ), 0u );
        }
    }

    if ( isReset && thread < head.mPoolPages ) {
        StoreBufferValue<uint4>( head.mOwners, thread * sizeof( uint4 ), uint4( 0 ) );
    }

    if ( thread < head.mLevels * kShadowMarkWords ) {
        StoreBufferValue<uint>( head.mStale, thread * sizeof( uint ), 0u );
    }

    if ( thread < kShadowCounts ) {
        StoreBufferValue<uint>( head.mCounts, thread * sizeof( uint ), 0u );
    }
}
