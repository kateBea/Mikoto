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

// Sky and ground light for cloud ambient ( 38c ), once per frame, from the atmosphere's
// environment cube. Hillaire lights clouds with a top ambient from the sky and a bottom ambient
// from the ground ( "Physically Based Sky, Atmosphere and Cloud Rendering in Frostbite",
// SIGGRAPH 2016 Physically Based Shading course ):
//
//   sky    = E_sky / pi                      the cosine-weighted mean sky radiance from above
//   ground = albedo / pi ( E_sun cos( sun ) + E_sky )   the radiance of a Lambertian ground
//
// E_sky is integrated with cosine-weighted directions on the upper hemisphere: with the pdf
// cos / pi, E_sky / pi is the plain mean of the sampled radiance.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/Atmosphere_Helpers.slang"

struct CloudAmbientParameters {
    uint64_t mAtmosphere;
    uint64_t mOutput;
    uint mEnvironment;
    uint mTransmittance;
    uint mSampler;
    uint mPadding;
};

MKT_DECLARE_TEXTURE_SRV( TextureCube<float4> ) ambientEnvironments;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) ambientTransmittance;
MKT_DECLARE_SAMPLERS ambientSamplers;
MKT_DECLARE_PUSH_CONSTANT( CloudAmbientParameters, parameters );

static const uint kCloudAmbientSamples = 64u;
static const float kCloudGoldenAngle = 2.39996323;// pi ( 3 - sqrt( 5 ) ).
static const float kCloudPi = 3.14159265;

groupshared float3 gSky[kCloudAmbientSamples];

// The i-th of n cosine-weighted directions on the upper hemisphere: a Fibonacci spiral on the
// unit disk, lifted onto the hemisphere ( Malley's method ).
float3 CloudHemisphereDirection( uint i, uint n ) {
    float radius = sqrt( ( i + 0.5 ) / n );
    float angle = i * kCloudGoldenAngle;
    float2 disk = radius * float2( cos( angle ), sin( angle ) );

    return float3( disk.x, sqrt( saturate( 1 - dot( disk, disk ) ) ), disk.y );
}

[shader( "compute" )]
[numthreads( kCloudAmbientSamples, 1, 1 )]
void main( uint3 thread : SV_GroupThreadID ) {
    SamplerState linearSampler = ambientSamplers[parameters.mSampler];
    float3 direction = CloudHemisphereDirection( thread.x, kCloudAmbientSamples );
    gSky[thread.x] = ambientEnvironments[parameters.mEnvironment].SampleLevel( linearSampler, direction, 0 ).rgb;

    GroupMemoryBarrierWithGroupSync();

    if ( thread.x != 0 ) {
        return;
    }

    float3 sky = 0;

    for ( uint i = 0; i < kCloudAmbientSamples; ++i ) {
        sky += gSky[i];
    }

    sky /= kCloudAmbientSamples;

    AtmosphereData atmosphere = LoadBufferValue<AtmosphereData>( parameters.mAtmosphere, 0 );
    float3 sun = AtmosSurfaceSun( atmosphere, float3( 0 ), ambientTransmittance[parameters.mTransmittance], linearSampler );
    float3 groundIrradiance = sun * saturate( atmosphere.mSunDirection.y ) + sky * kCloudPi;
    float3 ground = atmosphere.mGround.rgb / kCloudPi * groundIrradiance;

    StoreBufferValue<float4>( parameters.mOutput, 0, float4( sky, 1 ) );
    StoreBufferValue<float4>( parameters.mOutput, sizeof( float4 ), float4( ground, 1 ) );
}
