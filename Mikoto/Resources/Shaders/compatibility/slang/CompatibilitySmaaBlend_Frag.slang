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

// The compatibility renderer's SMAA, pass three: the mix ( ../../slang/base/Smaa_Helpers.slang ).

#include "../../slang/base/Smaa_Helpers.slang"

struct SmaaParameters {
    int2 LastPixel;
    float Threshold;
};

[[vk::binding( 0, 0 )]] ConstantBuffer<SmaaParameters> parameters : register( b0 );
[[vk::binding( 1, 0 )]] Texture2D<float4> toneMapped : register( t1 );
[[vk::binding( 3, 0 )]] Texture2D<float4> weights : register( t3 );

[shader( "fragment" )]
float4 main( float4 position : SV_Position ) : SV_Target0 {
    return BlendSmaa( toneMapped, weights, int2( position.xy ), parameters.LastPixel, true );
}
