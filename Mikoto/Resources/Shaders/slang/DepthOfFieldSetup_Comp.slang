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

// Half-resolution colour with its CoC, from the scene's colour and depth.

#include "base/DepthOfField.slang"

struct Parameters {
    Pointer mFrame;
    uint mColor;
    uint mDepth;
    uint mOutput;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    DofFrame frame = LoadBufferValue<DofFrame>( parameters.mFrame, 0 );

    if ( any( thread.xy >= uint2( frame.mHalfWidth, frame.mHalfHeight ) ) ) {
        return;
    }

    float4 samples[kBilinearTapCount];

    for ( uint index = 0; index < kBilinearTapCount; ++index ) {
        int2 source = int2( thread.xy * 2 + uint2( index & 1, index >> 1 ) );
        samples[index] = float4( DofClampColor( DofLoad( parameters.mColor, source ).rgb ), GetFullCoC( DofLoad( parameters.mDepth, source ).x, frame ) );
    }

    float4 reduced = ReduceByCoC( samples, 2.0 * kDofFocusRadius );
    dofOutputs[parameters.mOutput][thread.xy] = float4( reduced.rgb, 0.5 * reduced.a );
}
