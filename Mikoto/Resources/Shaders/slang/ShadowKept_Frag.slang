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


// Copies the map of what stands still in one of the sun's cascades ( renderer/KeptCascade ). Its texture repeats: the
// light's view starts at mShift and goes on at the beginning where the texture ends.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    uint2 mShift;
    uint mMap;
    uint mSize;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) maps;

[shader( "fragment" )]
float main( float2 uv : TEXCOORD0, float4 position : SV_Position ) : SV_Depth {
    uint2 texel = ( uint2( position.xy ) + parameters.mShift ) % parameters.mSize;
    return maps[parameters.mMap].Load( int3( texel, 0 ) ).r;
}
