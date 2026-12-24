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

// A 3x3 median of a gathered layer, each channel by itself: removes stray samples without
// blurring further.

#include "base/DepthOfField.slang"

struct Parameters {
    uint mInput;
    uint mOutput;
    uint mWidth;
    uint mHeight;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kMedianSamples = 9;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= uint2( parameters.mWidth, parameters.mHeight ) ) ) {
        return;
    }

    float4 values[kMedianSamples];

    // An insertion sort of min/max swaps, so every channel sorts independently.
    for ( uint index = 0; index < kMedianSamples; ++index ) {
        values[index] = DofLoad( parameters.mInput, int2( thread.xy ) + int2( index % 3, index / 3 ) - 1 );

        for ( uint slot = index; slot > 0; --slot ) {
            float4 low = min( values[slot - 1], values[slot] );
            values[slot] = max( values[slot - 1], values[slot] );
            values[slot - 1] = low;
        }
    }

    dofOutputs[parameters.mOutput][thread.xy] = values[kMedianSamples / 2];
}
