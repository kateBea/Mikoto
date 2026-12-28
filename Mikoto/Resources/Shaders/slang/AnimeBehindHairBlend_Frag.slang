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

// Lays what AnimeBehindHair_Frag drew over the hair before it, by blending.

#include "base/Memory_Helpers.slang"

struct Parameters {
    uint mLayer;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) images;

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 screen : SV_Position ) : SV_Target0 {
    float4 layer = images[parameters.mLayer].Load( int3( int2( screen.xy ), 0 ) );
    if ( layer.a <= 0.0 ) {
        discard;
    }

    return layer;
}
