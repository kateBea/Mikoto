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

// Lays the hair's order-independent accumulation over the scene ( HairModule; McGuire and
// Bavoil 2013 ). With A the accumulated ( sum w alpha C, sum w alpha ) and L the accumulated
// sum -ln( 1 - alpha ):
//
//   C_hair = A.rgb / A.a           the weighted average colour of every strand fragment
//   alpha  = 1 - exp( -L )         1 - prod( 1 - alpha_i ), the hair's total opacity
//
// The pipeline blends with ( alpha, 1 - alpha ), so the scene keeps exp( -L ) of its colour.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    uint mAccumulation;
    uint mTransmittance;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;

// Below this opacity a pixel holds no hair worth blending.
static const float kMinimumOpacity = 1e-4;
static const float kMinimumWeight = 1e-5;

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    int3 pixel = int3( int2( position.xy ), 0 );
    float opacity = 1.0 - exp( -textures[parameters.mTransmittance].Load( pixel ).r );

    if ( opacity < kMinimumOpacity ) {
        discard;
    }

    float4 accumulated = textures[parameters.mAccumulation].Load( pixel );
    return float4( accumulated.rgb / max( accumulated.a, kMinimumWeight ), opacity );
}
