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

// Lays the air over the finished picture at each pixel's distance, in scenes without an atmosphere; with one, its
// own composite does it.

#include "Fog_Common.slang"

struct Parameters {
    uint64_t mCamera;
    uint mSource;
    uint mDepth;
    uint mSampler;
    uint mCopies;// 1: only fills a multisampled target with the picture
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0 ) : SV_Target0 {
    float4 color = textures[parameters.mSource].SampleLevel( samplers[parameters.mSampler], uv, 0.0 );

    if ( parameters.mCopies != 0 ) {
        return color;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    uint width;
    uint height;
    textures[parameters.mDepth].GetDimensions( width, height );
    int2 pixel = clamp( int2( uv * float2( width, height ) ), int2( 0 ), int2( width, height ) - 1 );
    float depth = textures[parameters.mDepth].Load( int3( pixel, 0 ) ).r;

    if ( depth >= 1.0 ) {
        color.rgb = ApplyAirToSky( camera.mAir, camera, uv, color.rgb, false );
        return float4( max( color.rgb + GetLightShafts( camera.mAir, uv, camera.mPlanes.y ), 0.0 ), color.a );
    }

    float3 view = CameraViewFromDepth( camera, float2( uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0 ), depth );
    float distance = camera.mProjection[3][3] != 0.0 ? abs( view.z ) : length( view );
    color.rgb = ApplyAir( GetAirLight( camera.mAir, camera, uv, distance ), color.rgb );
    return float4( max( color.rgb + GetLightShafts( camera.mAir, uv, distance ), 0.0 ), color.a );
}
