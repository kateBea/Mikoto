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

// Path guiding's resolve ( base/PathGuiding.slang ), after the reference trace: one thread per slot
// adds the frame's fixed-point sums to the slot's totals, keeps their sum and the sample count, and
// clears the sums; on a reset frame it clears every slot instead.

#define MKT_PATH_GUIDING_RESOLVE 1

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/PathGuiding.slang"

struct Parameters {
    uint64_t mFrame;// the PathGuidingFrame
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kPathGuidingGroupSize = 256;

[shader( "compute" )]
[numthreads( kPathGuidingGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    PathGuidingFrame frame = LoadPathGuidingFrame( parameters.mFrame );
    uint slot = thread.x;

    if ( slot >= frame.mCapacity ) {
        return;
    }

    uint sumBase = slot * kPathGuidingSumWords * sizeof( uint );
    uint totalBase = slot * kPathGuidingTotalWords * sizeof( float );

    if ( frame.mReset != 0 ) {
        StoreBufferValue( frame.mKeys, slot * sizeof( uint ), 0u );

        for ( uint word = 0; word < kPathGuidingSumWords; ++word ) {
            StoreBufferValue( frame.mSums, sumBase + word * sizeof( uint ), 0u );
        }

        for ( uint word = 0; word < kPathGuidingTotalWords; ++word ) {
            StoreBufferValue( frame.mBins, totalBase + word * sizeof( float ), 0.0 );
        }

        return;
    }

    if ( LoadRWBufferValue<uint>( frame.mKeys, slot * sizeof( uint ) ) == 0u ) {
        return;
    }

    uint samples = LoadRWBufferValue<uint>( frame.mSums, sumBase + kPathGuidingBins * sizeof( uint ) );

    if ( samples == 0u ) {
        return;
    }

    float total = 0.0;

    for ( uint bin = 0; bin < kPathGuidingBins; ++bin ) {
        uint sum = LoadRWBufferValue<uint>( frame.mSums, sumBase + bin * sizeof( uint ) );
        float weight = LoadRWBufferValue<float>( frame.mBins, totalBase + bin * sizeof( float ) ) + float( sum ) / kPathGuidingScale;
        StoreBufferValue( frame.mBins, totalBase + bin * sizeof( float ), weight );
        StoreBufferValue( frame.mSums, sumBase + bin * sizeof( uint ), 0u );
        total += weight;
    }

    float count = LoadRWBufferValue<float>( frame.mBins, totalBase + ( kPathGuidingBins + 1u ) * sizeof( float ) ) + float( samples );
    StoreBufferValue( frame.mBins, totalBase + kPathGuidingBins * sizeof( float ), float2( total, count ) );
    StoreBufferValue( frame.mSums, sumBase + kPathGuidingBins * sizeof( uint ), 0u );
}
