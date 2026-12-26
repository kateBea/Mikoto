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

// Blurs a texture in one direction, as cheap thermal sensors do by themselves.

#include "Mikoto.slang"

struct Blur {
    Texture source;
    RWTexture result;
    float2 direction;
};
MKT_SHADER_PARAMETERS( Blur, blur );

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void Main( uint3 id : SV_DispatchThreadID ) {
    static const float kWeights[4] = { 0.29, 0.235, 0.09, 0.03 };
    const float2 size = float2( blur.result.GetSize() );
    const float2 uv = ( id.xy + 0.5 ) / size;
    float sum = blur.source.Sample( uv ).r * kWeights[0];

    for ( int step = 1; step < 4; ++step ) {
        const float2 offset = blur.direction * step * 1.5 / size;
        sum += ( blur.source.Sample( uv + offset ).r + blur.source.Sample( uv - offset ).r ) * kWeights[step];
    }

    blur.result[id.xy] = float4( sum );
}
