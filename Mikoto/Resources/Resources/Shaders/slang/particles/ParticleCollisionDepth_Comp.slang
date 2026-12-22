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

// Copies the main view's depth at a fixed, smaller size into the world's GPU particle
// storage, where the simulation reads it next frame for depth collision. Each texel takes
// the depth at its centre ( ordinary Z: 0 near, 1 far ).

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

static const uint kCollisionDepthGroupSize = 8;

MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) sources;

struct CollisionDepthParameters {
    Pointer mOutput;
    uint2 mSourceSize;
    uint2 mOutputSize;
    uint mSource;
};
MKT_DECLARE_PUSH_CONSTANT( CollisionDepthParameters, parameters );

[shader( "compute" )]
[numthreads( kCollisionDepthGroupSize, kCollisionDepthGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= parameters.mOutputSize ) ) {
        return;
    }

    float2 uv = ( float2( thread.xy ) + 0.5 ) / float2( parameters.mOutputSize );
    uint2 pixel = min( uint2( uv * float2( parameters.mSourceSize ) ), parameters.mSourceSize - 1 );
    float depth = sources[parameters.mSource].Load( int3( pixel, 0 ) );

    StoreBufferValue<float>( parameters.mOutput, ( thread.y * parameters.mOutputSize.x + thread.x ) * sizeof( float ), depth );
}
