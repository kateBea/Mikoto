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


// The compatibility renderer's lens: the same spectral chromatic aberration as the forward
// renderer ( ../../slang/base/ChromaticAberration_Helpers.slang ), read from the tone-mapped image,
// since this renderer tone-maps in its scene pass.

#include "../../slang/base/ChromaticAberration_Helpers.slang"

struct ChromaticAberrationParameters {
    float2 TexelSize;
    float Width;      // the fringe's width at a corner, percent of the half-diagonal
    float StartOffset;// field height the fringe starts at ( 0 centre, 1 corner )
};

[[vk::binding( 0, 0 )]] ConstantBuffer<ChromaticAberrationParameters> parameters : register( b0 );
[[vk::binding( 1, 0 )]] Texture2D<float4> toneMapped : register( t1 );
[[vk::binding( 2, 0 )]] SamplerState linearClamp : register( s2 );

struct ToneMappedSource : IChromaticAberrationSource {
    float3 Sample( float2 uv ) {
        return toneMapped.SampleLevel( linearClamp, uv, 0 ).rgb;
    }
};

[shader( "fragment" )]
float4 main( float4 position : SV_Position ) : SV_Target0 {
    float2 uv = position.xy * parameters.TexelSize;
    float4 color = toneMapped.SampleLevel( linearClamp, uv, 0 );
    ToneMappedSource source;
    color.rgb = SampleChromaticAberration( source, uv, 1.0 / parameters.TexelSize, parameters.Width, parameters.StartOffset );
    return color;
}
