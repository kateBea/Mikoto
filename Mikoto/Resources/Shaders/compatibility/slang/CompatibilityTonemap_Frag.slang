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


// No ACES 2.0 LUTs here: the compatibility renderer has no bindless arrays ( Tonemap_Helpers ).
#define MKT_TONEMAP_WITHOUT_LUTS
#include "../../slang/base/Tonemap_Helpers.slang"

struct TonemapParameters {
    float4 ClearColor;
    float Exposure;
    int ToneMapper;
};

[[vk::binding( 0, 0 )]] ConstantBuffer<TonemapParameters> parameters : register( b0 );
[[vk::binding( 1, 0 )]] Texture2D<float4> sceneColor : register( t1 );

[shader( "fragment" )]
float4 main( float4 position : SV_Position ) : SV_Target0 {
    float4 hdr = sceneColor.Load( int3( int2( position.xy ), 0 ) );

    // The HDR target accumulates source-over coverage against transparent black.
    // Add the authored display-space clear color where the scene has no coverage.
    if ( hdr.a <= 0.0 ) {
        return parameters.ClearColor;
    }

    // SDR output, sRGB-encoded, as the forward renderer's previews and thumbnails.
    float4 mapped = ApplyToneMapping( float4( hdr.rgb / hdr.a, 1.0 ), parameters.ToneMapper, parameters.Exposure, MakeSrgbDisplayOutput() );
    return lerp( parameters.ClearColor, mapped, saturate( hdr.a ) );
}
