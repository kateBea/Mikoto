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

// Lays the accumulated transparency over the scene ( TransparencyModule ). With A the
// accumulated ( sum w C, sum w ) and L the accumulated extinction sum sigma per channel:
//
//   C_t   = A.rgb / A.a       the weighted average colour of the transparent fragments
//   T     = exp( -L )         the light every fragment lets through, prod( 1 - alpha_i ( 1 - c_i ) )
//   O     = 1 - exp( -L_a )   the layer's coverage, prod over 1 - alpha_i
//   C'    = C_scene T + C_t O
//
// Without colour, O = 1 - T. With colour, T filters what is behind per channel while the
// layer's own colour is weighted by its coverage O, so a red glass stays red over black.
//
// T is per channel when transparency is coloured, which one blend factor cannot express, so
// the resolve draws twice: the filter stage multiplies the scene by T ( blend ZERO, SRC_COLOR )
// and the add stage adds C_t ( 1 - T ) ( blend ONE, ONE ).

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    uint mAccumulation;
    uint mExtinction;
    uint mStage;
    uint mColored;// the extinction target holds three channels; otherwise only red
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;

static const uint kStageFilter = 0;

// Below this opacity a pixel holds no transparency worth blending.
static const float kMinimumOpacity = 1e-4;
static const float kMinimumWeight = 1e-8;

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    int3 pixel = int3( int2( position.xy ), 0 );
    float4 extinction = textures[parameters.mExtinction].Load( pixel );

    float3 transmittance = exp( -( parameters.mColored != 0 ? extinction.rgb : extinction.rrr ) );
    float opacity = parameters.mColored != 0 ? 1.0 - exp( -extinction.a ) : 1.0 - transmittance.r;

    // A white filter lets everything through yet still reflects at its coverage.
    if ( max( opacity, 1.0 - min( transmittance.r, min( transmittance.g, transmittance.b ) ) ) < kMinimumOpacity ) {
        discard;
    }

    if ( parameters.mStage == kStageFilter ) {
        return float4( transmittance, 1.0 );
    }

    float4 accumulated = textures[parameters.mAccumulation].Load( pixel );
    return float4( accumulated.rgb / max( accumulated.a, kMinimumWeight ) * opacity, 0.0 );
}
