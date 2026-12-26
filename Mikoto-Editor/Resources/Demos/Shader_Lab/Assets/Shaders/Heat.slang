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

// What a thermal camera sees: how much every surface gets from the warm things around it, at half the view's size.
// HeatBlur.slang and HeatOverlay.slang do the rest, and ShaderLabHeat.cs puts the steps into the frame.

#include "Mikoto.slang"

struct Heat {
    Buffer<float4> sources;// a place and how warm it is
    uint sourceCount;
    RWTexture heat;
};
MKT_SHADER_PARAMETERS( Heat, heat );

[shader( "compute" )]
[numthreads( 8, 8, 1 )]
void Gather( uint3 id : SV_DispatchThreadID ) {
    const float2 uv = ( id.xy + 0.5 ) / heat.heat.GetSize();

    // The sky is cold.
    if ( SampleRawDepth( uv ) >= 1 ) {
        heat.heat[id.xy] = float4( 0 );
        return;
    }

    const float3 place = SamplePosition( uv );
    const float3 normal = SampleNormal( uv );
    float warmth = 0.12 + 0.05 * saturate( normal.y );

    for ( uint index = 0; index < heat.sourceCount; ++index ) {
        const float4 source = heat.sources[index];
        const float3 toSource = source.xyz - place;
        const float distance = length( toSource );
        const float facing = 0.35 + 0.65 * saturate( dot( normal, toSource / max( distance, 0.001 ) ) );

        warmth += source.w * facing / ( 1 + distance * distance * 2.5 );
    }

    heat.heat[id.xy] = float4( saturate( warmth ) );
}
