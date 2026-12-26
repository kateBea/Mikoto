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

// The atmosphere's haze between the camera and things: light and transmittance up to 32 distances along 32 x 32
// view rays, for GetHaze in base/AirLight.slang.

#include "Atmosphere_Common.slang"

MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) hazeOutputs;

static const uint kHazeFirstSamples = 2;

[shader( "compute" )]
[numthreads( kVolumeGroupSide, kVolumeGroupSide, kVolumeGroupSide )]
void main( uint3 cell : SV_DispatchThreadID ) {
    AtmosphereData a = Atmosphere();
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float3 origin;
    float3 direction;
    AtmosCameraRay( camera, ( float2( cell.xy ) + 0.5 ) / float( kAtmosHazeSize ), a, origin, direction );

    // Distances count from where the ray enters the air: a camera far outside wastes none of them on space.
    float entry = max( 0.0, AtmosEntryDistance( a, origin, direction ) );
    float depth = float( cell.z ) / float( kAtmosHazeLastSlice );
    depth = depth * depth * a.mGround.w;

    AtmosIntegration haze = AtmosIntegrate( a, origin, direction, a.mSunDirection.xyz, entry + depth, kHazeFirstSamples + cell.z, true, false, false );
    hazeOutputs[parameters.mHazeRadiance][cell] = float4( min( haze.mRadiance * a.mSunIlluminance.xyz, float3( kAtmosMaxRadiance ) ), 1.0 );
    hazeOutputs[parameters.mHazeTransmittance][cell] = float4( haze.mTransmittance, 1.0 );
}
