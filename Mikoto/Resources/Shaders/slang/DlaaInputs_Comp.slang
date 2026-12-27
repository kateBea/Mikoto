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

// What NVIDIA's network wants to know beside the picture ( renderer/TemporalModule ): the depth buffer as a
// plain image, motion in pixels, and how bright the picture will be shown.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/Temporal_Helpers.slang"

struct DlaaInputParameters {
    Pointer mFrame;
    uint mDepth;
    uint mMotion;
    uint mOutputDepth;
    uint mOutputMotion;
    uint mOutputExposure;// one pixel
};
MKT_DECLARE_PUSH_CONSTANT( DlaaInputParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    TemporalFrame frame = LoadBufferValue<TemporalFrame>( parameters.mFrame, 0 );
    uint2 pixel = thread.xy;
    if ( any( pixel >= frame.mSize ) ) {
        return;
    }

    if ( all( pixel == uint2( 0 ) ) ) {
        images[parameters.mOutputExposure][pixel] = float4( frame.mExposure );
    }

    float2 motion = textures[parameters.mMotion].Load( int3( pixel, 0 ) ).xy;
    images[parameters.mOutputDepth][pixel] = float4( textures[parameters.mDepth].Load( int3( pixel, 0 ) ).r );
    images[parameters.mOutputMotion][pixel] = float4( motion * float2( frame.mSize ), 0.0, 0.0 );
}
