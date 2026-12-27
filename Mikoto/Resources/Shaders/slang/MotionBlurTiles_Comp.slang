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

// Motion blur: the longest streak of each tile ( base/MotionBlur_Helpers.slang ).

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/MotionBlur_Helpers.slang"

struct MotionBlurParameters {
    uint2 mSize;
    uint mMotion;
    uint mOutput;
    float mShutter;
};
MKT_DECLARE_PUSH_CONSTANT( MotionBlurParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 tiles = ( parameters.mSize + uint( kMotionBlurTile ) - 1 ) / uint( kMotionBlurTile );
    if ( any( thread.xy >= tiles ) ) {
        return;
    }

    float2 longest = float2( 0.0 );
    uint2 first = thread.xy * uint( kMotionBlurTile );
    uint2 end = min( first + uint( kMotionBlurTile ), parameters.mSize );

    for ( uint y = first.y; y < end.y; ++y ) {
        for ( uint x = first.x; x < end.x; ++x ) {
            float2 streak = GetStreak( textures[parameters.mMotion].Load( int3( int2( x, y ), 0 ) ).xy, float2( parameters.mSize ), parameters.mShutter );
            longest = dot( streak, streak ) > dot( longest, longest ) ? streak : longest;
        }
    }

    images[parameters.mOutput][thread.xy] = float4( longest, 0.0, 0.0 );
}
