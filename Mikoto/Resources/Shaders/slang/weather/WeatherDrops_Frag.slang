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

// A drop, a flake or a splash. Written with its opacity already in the color.

#include "base/Camera_Helpers.slang"
#include "weather/Precipitation.slang"

struct Parameters {
    uint64_t mDrops;
    uint64_t mCamera;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

struct DropVertex {
    float4 mPosition : SV_Position;
    float2 mPlace : TEXCOORD0;// from -1 to 1
    nointerpolation float4 mColor : TEXCOORD1;
    nointerpolation float mKind : TEXCOORD2;
};

[shader( "fragment" )]
float4 main( DropVertex input ) : SV_Target0 {
    float radius = length( input.mPlace );
    float cover;

    if ( input.mKind < 0.5 ) {
        cover = ( 1.0 - abs( input.mPlace.x ) ) * smoothstep( 1.0, 0.6, abs( input.mPlace.y ) );
    }
    else if ( input.mKind < 1.5 ) {
        cover = smoothstep( 1.0, 0.35, radius );
    }
    else {
        // A crown that opens, with a few droplets above.
        float life = input.mKind - 2.0;
        float ring = abs( radius - lerp( 0.25, 0.8, life ) );
        cover = smoothstep( 0.25, 0.0, ring ) * smoothstep( -0.6, 0.2, input.mPlace.y );
    }

    float alpha = saturate( cover * input.mColor.a );

    if ( alpha <= 0.001 ) {
        discard;
    }

    return float4( min( input.mColor.rgb, 60000.0 ) * alpha, alpha );
}
