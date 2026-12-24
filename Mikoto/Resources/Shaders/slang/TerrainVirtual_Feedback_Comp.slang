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

// Compacts the terrain virtual texture's request bits ( base/TerrainVirtual_Helpers ) into a list
// the CPU reads back: one thread per 32-bit word, which it clears for the next frame. Each set
// bit appends its page entry; past kTerrainVirtualMaxFeedback entries the rest are dropped and
// requested again by later frames.
//
// Feedback layout: [ count, entry 0, entry 1, ... ].

#include "base/Memory_Helpers.slang"
#include "base/TerrainVirtual_Helpers.slang"

static const uint kFeedbackGroupSize = 64;
static const uint kTerrainVirtualMaxFeedback = 4096;// TerrainVirtualTexture::kMaxFeedback.

struct FeedbackParameters {
    Pointer mRequests;
    Pointer mFeedback;
    uint mWords;
};

MKT_DECLARE_PUSH_CONSTANT( FeedbackParameters, parameters );

[shader( "compute" )]
[numthreads( kFeedbackGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mWords ) {
        return;
    }

    uint offset = thread.x * sizeof( uint );
    uint bits = LoadRWBufferValue<uint>( parameters.mRequests, offset );

    if ( bits == 0 ) {
        return;
    }

    StoreBufferValue<uint>( parameters.mRequests, offset, 0 );

    while ( bits != 0 ) {
        uint bit = firstbitlow( bits );
        bits &= bits - 1;

        uint slot = InterlockedAddBufferUint( parameters.mFeedback, 0, 1 );
        if ( slot < kTerrainVirtualMaxFeedback ) {
            StoreBufferValue<uint>( parameters.mFeedback, ( 1 + slot ) * sizeof( uint ), thread.x * 32 + bit );
        }
    }
}
