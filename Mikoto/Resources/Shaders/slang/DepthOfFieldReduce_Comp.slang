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

// The next coarser level of the gather's source.

#include "base/DepthOfField.slang"

struct Parameters {
    uint mInput;
    uint mOutput;
    uint mWidth;// of the output
    uint mHeight;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= uint2( parameters.mWidth, parameters.mHeight ) ) ) {
        return;
    }

    float4 samples[kBilinearTapCount];

    for ( uint index = 0; index < kBilinearTapCount; ++index ) {
        samples[index] = DofLoad( parameters.mInput, int2( thread.xy * 2 + uint2( index & 1, index >> 1 ) ) );
    }

    dofOutputs[parameters.mOutput][thread.xy] = ReduceByCoC( samples, kDofFocusRadius );
}
