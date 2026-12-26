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

// Empties the pages that are drawn this frame: nothing stands between them and the end of the depth range.

#include "base/Memory_Helpers.slang"
#include "base/ShadowPages.slang"

struct Parameters {
    uint64_t mFrame;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kThreads = 64;
static const uint kTexelsPerThread = 64;
static const uint kThreadsPerPage = kShadowPageTexels / kTexelsPerThread;

[shader( "compute" )]
[numthreads( kThreads, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID ) {
    ShadowPagesHead head = LoadShadowPages( parameters.mFrame );
    uint index = group.x * kThreads + thread;
    uint page = index / kThreadsPerPage;
    if ( page >= LoadBufferValue<uint>( head.mCounts, kShadowCountDrawn * sizeof( uint ) ) ) {
        return;
    }

    uint place = LoadBufferValue<uint>( head.mLists, ( 2 * head.mPoolPages + page ) * sizeof( uint ) );
    uint first = place * kShadowPageTexels + ( index % kThreadsPerPage ) * kTexelsPerThread;
    for ( uint texel = 0; texel < kTexelsPerThread; ++texel ) {
        StoreBufferValue<float>( head.mPool, ( first + texel ) * sizeof( float ), 1.0 );
    }
}
