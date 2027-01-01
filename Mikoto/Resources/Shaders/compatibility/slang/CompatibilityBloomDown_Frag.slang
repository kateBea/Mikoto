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

// A step down the bloom's pyramid, as BloomDown_Frag.slang.

#include "../../slang/base/Bloom_Helpers.slang"

struct BloomParameters {
    float2 TargetSize;
    float Threshold;
    float Limit;
    uint IsFirst; // takes only what is bright enough
};

[[vk::binding( 0, 0 )]] ConstantBuffer<BloomParameters> parameters : register( b0 );
[[vk::binding( 1, 0 )]] Texture2D source : register( t1 );
[[vk::binding( 2, 0 )]] SamplerState sourceSampler : register( s2 );

[shader( "fragment" )]
float4 main( float4 position : SV_Position ) : SV_Target0 {
    float2 uv = position.xy / parameters.TargetSize;
    return float4( BloomDownsample( source, sourceSampler, uv, parameters.Threshold, parameters.Limit, parameters.IsFirst != 0 ), 1.0 );
}
