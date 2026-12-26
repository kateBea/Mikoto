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

// The motion of every pixel, as temporal anti-aliasing uses it: gray stands still, red moves sideways, green up
// or down.

#include "base/Memory_Helpers.slang"

struct Parameters {
    uint mMotion;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;

static const float kShownPixels = 16.0;// a frame, for full color

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    uint width;
    uint height;
    textures[parameters.mMotion].GetDimensions( width, height );
    float2 size = float2( width, height );
    int2 pixel = int2( min( uint2( uv * size ), uint2( width, height ) - 1 ) );
    float2 motion = textures[parameters.mMotion].Load( int3( pixel, 0 ) ).xy * size;
    return float4( 0.5 + clamp( motion / kShownPixels, -1.0, 1.0 ) * 0.5, 0.5, 1.0 );
}
