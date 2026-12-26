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

// How much of its history NRD may keep, per pixel: little where the light has changed since the last frame.
// DenoiserLightChange_Comp measured that at one pixel of each block; a single path says little, so
// neighboring blocks are summed.
//
//   confidence = 1 - k · Σ | L_now - L_before | / Σ max( L_now, L_before )

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    uint mLightChange;// change in x, brightness in y
    uint mOutput;
    uint mWidth;
    uint mHeight;
    uint mBlockSize;  // pixels per block and axis; zero without a measurement
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

static const int kConfidenceRadius = 2;
static const float kConfidenceSensitivity = 4.0;
static const float kConfidenceEpsilon = 1e-4;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mWidth || thread.y >= parameters.mHeight ) {
        return;
    }

    float confidence = 1.0;

    if ( parameters.mBlockSize != 0 ) {
        int2 block = int2( thread.xy / parameters.mBlockSize );
        int2 last = int2( ( parameters.mWidth - 1 ) / parameters.mBlockSize, ( parameters.mHeight - 1 ) / parameters.mBlockSize );
        float2 sum = 0.0;

        for ( int y = -kConfidenceRadius; y <= kConfidenceRadius; ++y ) {
            for ( int x = -kConfidenceRadius; x <= kConfidenceRadius; ++x ) {
                sum += textures[parameters.mLightChange].Load( int3( clamp( block + int2( x, y ), int2( 0 ), last ), 0 ) ).xy;
            }
        }

        confidence = saturate( 1.0 - kConfidenceSensitivity * sum.x / max( sum.y, kConfidenceEpsilon ) );
    }

    images[parameters.mOutput][thread.xy] = float4( confidence, 0.0, 0.0, 0.0 );
}
