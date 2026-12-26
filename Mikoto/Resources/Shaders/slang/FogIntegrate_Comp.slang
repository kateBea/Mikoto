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

// Adds the lit cells of the fog's grid up from front to back, together with the atmosphere's haze: light and
// transmittance up to each cell's far side, for GetAirLight.
//
// Within a cell both media are even. Haze gives its transmittance t and light l over the step s; its own
// coefficients follow from them, and add to the fog's:
//
//   k_h = -ln( t ) / s,   S_h = l / I( k_h ),   I( k ) = ( 1 - e^( -k s ) ) / k
//
// https://pbr-book.org/4ed/Volume_Scattering/Transmittance

#include "Fog_Common.slang"

struct Parameters {
    uint64_t mFrame;
    uint64_t mCamera;
    uint mLighting;
    uint mExtinction;
    uint mRadiance;
    uint mTransmittance;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    AirFrame frame = LoadBufferValue<FogFrame>( parameters.mFrame, 0 ).mAir;
    if ( any( thread.xy >= frame.mGrid.xy ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float2 uv = ( float2( thread.xy ) + 0.5 ) / float2( frame.mGrid.xy );
    AirLight haze = GetClearAir();
    float3 radiance = 0.0;
    float3 transmittance = 1.0;
    float start = 0.0;

    for ( uint slice = 0; slice < frame.mGrid.z; ++slice ) {
        uint3 cell = uint3( thread.xy, slice );
        float3 source = volumes[parameters.mLighting].Load( int4( cell, 0 ) ).rgb;
        float3 extinction = volumes[parameters.mExtinction].Load( int4( cell, 0 ) ).rgb;
        float end = GetFogSliceDistance( frame, float( slice ) + 1.0 );
        float step = end - start;

        AirLight next = GetHaze( frame, camera, uv, end );
        float3 left = 1.0 / max( haze.mTransmittance, kAirMinimumTransmittance );
        float3 hazeExtinction = -log( clamp( next.mTransmittance * left, kAirMinimumTransmittance, 1.0 ) ) / step;
        source += max( next.mRadiance - haze.mRadiance, 0.0 ) * left / GetSegmentIntegral( hazeExtinction, step );
        extinction += hazeExtinction;

        radiance += transmittance * source * GetSegmentIntegral( extinction, step );
        transmittance *= exp( -extinction * step );
        volumeOutputs[parameters.mRadiance][cell] = float4( min( radiance, 60000.0 ), 0.0 );
        volumeOutputs[parameters.mTransmittance][cell] = float4( transmittance, 1.0 );
        haze = next;
        start = end;
    }
}
