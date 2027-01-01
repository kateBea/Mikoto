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

// A picture or a soft disc, in the light it has of its own, behind the fog. Straight alpha, as Particle_Frag.slang.

#include "base/CompatibilityFog.slang"
#include "base/CompatibilityParticle.slang"

[[vk::binding( 2, 0 )]] SamplerState pictureSampler : register( s2 );
[[vk::binding( 19, 0 )]] Texture2D picture : register( t19 );

static const float kLowestAlpha = 0.001;

// Smoke that was drawn to be lit from six sides gets the same light from all of them.
float3 GetSmokeLight() {
    float3 light = GetFogAmbient();

    for ( uint i = 0; i < frame.Lighting.x; ++i ) {
        if ( frame.Lights[i].PositionType.w <= 0.0 ) {
            light += frame.Lights[i].Radiance.rgb * 0.5 / kPi;
        }
    }

    return light;
}

[shader( "fragment" )]
float4 main( ParticleVaryings input ) : SV_Target0 {
    // Cells run left to right, then top to bottom.
    uint columns = max( input.Picture.x, 1u );
    uint rows = max( input.Picture.y, 1u );
    float2 cell = float2( input.Picture.z % columns, input.Picture.z / columns );
    float2 uv = ( input.Local * float2( 0.5, -0.5 ) + 0.5 + cell ) / float2( columns, rows );
    float4 texel = picture.Sample( pictureSampler, uv );
    float radius = length( input.Local );
    float feather = max( input.Look.x, fwidth( radius ) );
    float4 color = input.Color;

    if ( input.Picture.w == kParticleDisc ) {
        color.a *= 1.0 - smoothstep( max( 0.0, 1.0 - feather ), 1.0, radius );
    }
    else if ( input.Picture.w == kParticleSmoke ) {
        color = float4( color.rgb * dot( texel.rgb, float3( 1.0 / 3.0 ) ) * GetSmokeLight(), color.a * texel.a );
    }
    else {
        color *= texel;
    }

    if ( color.a <= kLowestAlpha ) {
        discard;
    }

    return float4( EncodeSceneColor( ApplyFog( color.rgb * max( input.Look.y, 1.0 ), input.WorldPosition ) ).rgb, saturate( color.a ) );
}
