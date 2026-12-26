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

// The sky behind everything, and the air in front of it: haze, and with fog in the scene everything else that
// hangs in it ( base/AirLight.slang ).

#pragma once

#include "Atmosphere_Common.slang"
#include "base/AirLight.slang"

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    float4 color = AtmosRead( parameters.mSource, uv );
    if ( parameters.mStage == 5 ) {
        return color;
    }

    AtmosphereData a = Atmosphere();
    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCamera )[0];
    float3 observer = AtmosClampGround( a, AtmosPlanetPosition( a, camera.mViewPosition.xyz ) );
    float3 origin;
    float3 direction;
    AtmosCameraRay( camera, uv, a, origin, direction );

    if ( parameters.mStage == 7 ) {
        if ( a.mSunIlluminance.w < 0.5 ) {
            discard;
        }
        float angle = acos( clamp( dot( direction, a.mSunDirection.xyz ), -1, 1 ) );
        float edge = max( fwidth( angle ), 1e-5 );
        float disk = 1 - smoothstep( a.mSunDirection.w - edge, a.mSunDirection.w + edge, angle );
        if ( disk <= 0 ) {
            discard;
        }
        float3 sky = AtmosRead( parameters.mSkyView, AtmosSkyUv( a, observer, direction ) ).rgb;
        float solidAngle = AtmosPi * pow( sin( a.mSunDirection.w ), 2 );
        sky += disk * a.mSunIlluminance.xyz / max( solidAngle, 1e-6 ) * AtmosSunTransmittance( a, origin, direction );
        sky = ApplyAirToSky( camera.mAir, camera, uv, sky, a.mView.y >= 0.5 ) + GetLightShafts( camera.mAir, uv, camera.mPlanes.y );
        return float4( clamp( sky, 0.0, 60000.0 ), color.a );
    }

    uint width;
    uint height;
    textures[parameters.mDepth].GetDimensions( width, height );
    int2 pixel = clamp( int2( uv * float2( width, height ) ), int2( 0 ), int2( width, height ) - 1 );
    float depth = textures[parameters.mDepth].Load( int3( pixel, 0 ) ).r;

    if ( depth >= 1 ) {
        bool isSkyVisible = a.mSunIlluminance.w >= 0.5;
        float3 sky = isSkyVisible ? AtmosRead( parameters.mSkyView, AtmosSkyUv( a, observer, direction ) ).rgb : color.rgb;
        sky = ApplyAirToSky( camera.mAir, camera, uv, sky, isSkyVisible && a.mView.y >= 0.5 ) + GetLightShafts( camera.mAir, uv, camera.mPlanes.y );
        return float4( clamp( sky, 0.0, 60000.0 ), color.a );
    }

    // Measured in view space, like the haze's own distances: subtracting world positions far from the origin
    // would lose them.
    float distance = AtmosCameraDistance( camera, uv, depth );
    float3 air = ApplyAir( GetAirLight( camera.mAir, camera, uv, distance ), color.rgb ) + GetLightShafts( camera.mAir, uv, distance );
    return float4( max( air, 0.0 ), color.a );
}
