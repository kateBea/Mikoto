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

// Generate atmosphere lookup data selected by the pass parameters. Direction and altitude are
// reconstructed from texel coordinates before integrating the medium.

#pragma once

#include "Atmosphere_Common.slang"

// Stage IDs match the CPU LUT draws; transmittance and sky radiance use different integration budgets.
static const uint kAtmosTransmittanceStage = 0;
static const uint kAtmosEnvironmentStage = 3;

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    AtmosphereData a = Atmosphere();
    if ( parameters.mStage == kAtmosTransmittanceStage ) {
        return float4( AtmosIntegrateTransmittance( a, uv ), 1 );
    }

    if ( parameters.mStage == kAtmosEnvironmentStage ) {
        return float4( AtmosGroundSky( a, AtmosCubeDirection( uv, parameters.mFace ) ), 1 );
    }

    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCamera )[0];
    float3 origin = AtmosClampGround( a, AtmosPlanetPosition( a, camera.mViewPosition.xyz ) );
    float3 direction = AtmosSkyDirection( a, origin, uv );
    AtmosIntegration result = AtmosIntegrate( a, origin, direction, a.mSunDirection.xyz, 1e6, kAtmosSkyIntegrationSteps, true, false, true );

    return float4( min( result.mRadiance * a.mSunIlluminance.xyz, float3( kAtmosMaxRadiance ) ), 1 );
}
