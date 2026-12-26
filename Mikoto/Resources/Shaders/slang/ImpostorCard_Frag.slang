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

// Lights the cards of far models while they are drawn: the Forward path ( renderer/ImpostorModule ).

#include "base/AmbientLight.slang"
#include "base/ImpostorPoint.slang"
#include "base/Srgb_Helpers.slang"
#include "base/TerrainLighting_Helpers.slang"

static const float kPi = 3.14159265;

struct ImpostorPixel {
    float4 mColor : SV_Target0;
    float mDepth : SV_DepthGreaterEqual;
};

[shader( "fragment" )]
ImpostorPixel main( ImpostorVertex input ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    ImpostorPoint point = EvaluateImpostorPoint( input, camera );
    float3 albedo = point.mColor;
    float3 n = point.mNormal;
    float3 world = point.mWorld;
    float through = point.mThrough;
    float viewDepth = -point.mViewPosition.z;
    float3 view = camera.mProjection[3][3] != 0.0 ? camera.mViewMatrix[2].xyz : normalize( camera.mViewPosition.xyz - world );

    // A leaf of a thin-walled material sends its share of the light on to the other side.
    float3 lit = float3( 0.0 );
    LightIterator lights = GetLights( camera, point.mViewPosition, input.mPosition );
    LightInfo light;
    while ( GetNextLight( lights, world, light ) ) {
        IncomingLight arriving = GetIncomingLight( light, camera, world );
        float facing = dot( n, arriving.mDirection );
        float3 reflected = albedo * ( saturate( facing ) * ( 1.0 - 0.5 * through ) + saturate( -facing ) * 0.5 * through ) / kPi;

        float3 middle = normalize( arriving.mDirection + view );
        float roughness = max( point.mRoughness * point.mRoughness, 1e-3 );
        float spread = saturate( dot( n, middle ) );
        float lobe = spread * spread * ( roughness * roughness - 1.0 ) + 1.0;
        float highlight = 0.04 * roughness * roughness / ( kPi * lobe * lobe ) * 0.25 * saturate( facing );

        lit += arriving.mIlluminance * ( reflected + highlight ) *
            GetLightShadow( parameters.mShadows, parameters.mShadowCount, light, world, n, viewDepth, input.mPosition.xyz, GrassContact::eNone );
    }

    if ( parameters.mIrradiance != 0xFFFFFFFFu ) {
        float3 front = terrainEnvironments[parameters.mIrradiance].SampleLevel( terrainSamplers[parameters.mIrradianceSampler], n, 0 ).rgb;
        float3 back = terrainEnvironments[parameters.mIrradiance].SampleLevel( terrainSamplers[parameters.mIrradianceSampler], -n, 0 ).rgb;
        float3 sky = lerp( front, back, 0.5 * through ) * parameters.mAmbient;
        lit += albedo * GetAmbientLight( camera.mAmbientLight, world, n, sky );
    }

    ImpostorPixel output;
    output.mColor = float4( max( lit, 0.0 ), 1.0 );
    output.mDepth = point.mDepth;
    return output;
}
