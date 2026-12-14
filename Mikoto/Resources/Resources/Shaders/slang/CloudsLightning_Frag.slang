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

// A bolt's emissive core and glow, hidden behind opaque geometry and dimmed by the clouds
// between it and the camera.

#include "CloudsLightning_Common.slang"

// Gaussian cross-sections exp( -k y^2 ) across the ribbon: a sharp core and a wide, faint glow.
static const float kLightningCoreSharpness = 80.0;
static const float kLightningGlowSharpness = 5.0;
static const float kLightningGlowStrength = 0.12;
static const float kLightningCoreWhiteness = 0.65;// The core burns towards white.
static const float kLightningDepthTolerance = 0.02;
static const float kLightningMaxRadiance = 60000.0;
static const float kLightningMinimumW = 1e-8;

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) lightningDepth;

[shader( "fragment" )]
float4 main( LightningVertex input ) : SV_Target0 {
    CloudsFrameData frame = LoadCloudsFrame( parameters.mFrame );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    int2 pixel = clamp( int2( input.mPosition.xy ), int2( 0 ), int2( frame.mScreenSize ) - 1 );
    float depth = lightningDepth[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
    float2 uv = ( float2( pixel ) + 0.5 ) / frame.mScreenSize;
    float4 scene = mul( camera.mInverseViewProjection, float4( uv.x * 2 - 1, 1 - uv.y * 2, depth, 1 ) );

    bool orthographic = camera.mProjection[3][3] != 0;
    float3 forward = -camera.mViewMatrix[2].xyz;
    float3 direction = orthographic ? normalize( forward ) : normalize( input.mWorld - camera.mViewPosition.xyz );
    float distance = orthographic ? dot( input.mWorld - camera.mViewPosition.xyz, direction ) : length( input.mWorld - camera.mViewPosition.xyz );
    float3 origin = input.mWorld - direction * distance;

    if ( abs( scene.w ) > kLightningMinimumW && depth > 0 && depth < 1 ) {
        float sceneDistance = dot( scene.xyz / scene.w - origin, direction );

        if ( distance > sceneDistance + kLightningDepthTolerance ) {
            discard;
        }
    }

    float across = input.mUv.y * input.mUv.y;
    float core = exp( -across * kLightningCoreSharpness );
    float glow = exp( -across * kLightningGlowSharpness ) * kLightningGlowStrength;
    float3 color = lerp( input.mColorIntensity.rgb, float3( 1 ), kLightningCoreWhiteness * core );
    float3 transmittance = exp( -CloudLocalOpticalDepth( frame, origin, direction, distance ) );

    return float4( min( color * input.mColorIntensity.w * ( core + glow ) * transmittance, kLightningMaxRadiance ), 0 );
}
