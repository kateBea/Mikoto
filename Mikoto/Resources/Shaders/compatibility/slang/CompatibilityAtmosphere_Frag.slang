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

// The atmosphere's lookup tables and its sky as a panorama, without bindless tables. The panorama
// feeds the skybox and the image lighting like an authored one ( CompatibilityEnvironment.slang ).

#define MKT_ATMOSPHERE_FIXED_SLOTS
#include "../../slang/Atmosphere_Common.slang"
#include "base/CompatibilityEnvironment.slang"

// Match CompatibilityAtmosphereModule's stages.
static const uint kTransmittanceStage = 0u;
static const uint kMultipleScatteringStage = 1u;

struct AtmosphereParameters {
    AtmosphereData Atmosphere;
    uint2 Size;
    uint Stage;
    uint Padding;
};

[[vk::binding( 0, 0 )]] ConstantBuffer<AtmosphereParameters> atmosphere : register( b0 );
[[vk::binding( 1, 0 )]] Texture2D<float4> transmittanceLut : register( t1 );
[[vk::binding( 2, 0 )]] SamplerState lutSampler : register( s2 );
[[vk::binding( 3, 0 )]] Texture2D<float4> multipleScatteringLut : register( t3 );

float3 AtmosSunTransmittance( AtmosphereData a, float3 position, float3 sun ) {
    return AtmosSunTransmittance( a, position, sun, transmittanceLut, lutSampler );
}

float3 AtmosReadMultiple( float2 uv ) {
    return multipleScatteringLut.SampleLevel( lutSampler, uv, 0.0 ).rgb;
}

[shader( "fragment" )]
float4 main( float4 position : SV_Position ) : SV_Target0 {
    AtmosphereData a = atmosphere.Atmosphere;
    float2 uv = position.xy / float2( atmosphere.Size );

    if ( atmosphere.Stage == kTransmittanceStage ) {
        return float4( AtmosIntegrateTransmittance( a, uv ), 1.0 );
    }

    if ( atmosphere.Stage == kMultipleScatteringStage ) {
        float3 radiance = 0.0;
        float3 fraction = 0.0;

        for ( uint i = 0u; i < kAtmosMultipleDirectionCount; ++i ) {
            AtmosIntegration result = AtmosIntegrateMultipleDirection( a, uint2( position.xy ), i );
            radiance += result.mRadiance;
            fraction += result.mScatteringFraction;
        }

        return float4( AtmosSumMultipleScattering( radiance, fraction ), 1.0 );
    }

    return float4( AtmosGroundSky( a, EnvironmentDirection( uv ) ), 1.0 );
}
