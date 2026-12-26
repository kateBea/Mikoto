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

// A quad for each drop: rain as long as its streak, flakes and splashes square, all turned to the camera.

#include "base/Camera_Helpers.slang"
#include "weather/Precipitation.slang"

struct Parameters {
    uint64_t mDrops;
    uint64_t mCamera;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

struct DropVertex {
    float4 mPosition : SV_Position;
    float2 mPlace : TEXCOORD0;// from -1 to 1
    nointerpolation float4 mColor : TEXCOORD1;
    nointerpolation float mKind : TEXCOORD2;
};

[shader( "vertex" )]
DropVertex main( uint vertex : SV_VertexID, uint instance : SV_InstanceID ) {
    static const float2 kCorners[6] = { float2( -1, -1 ), float2( 1, -1 ), float2( 1, 1 ), float2( -1, -1 ), float2( 1, 1 ), float2( -1, 1 ) };
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    FallingDrop drop = LoadBufferValue<FallingDrop>( parameters.mDrops, instance * sizeof( FallingDrop ) );
    float2 corner = kCorners[vertex];

    float3 middle = 0.5 * ( drop.mTop.xyz + drop.mBottom.xyz );
    float3 toCamera = normalize( camera.mViewPosition.xyz - middle );
    float3 up = drop.mTop.xyz - drop.mBottom.xyz;
    float height = 0.5 * length( up );
    up = height > 1e-4 ? up / ( 2.0 * height ) : float3( camera.mViewMatrix[1][0], camera.mViewMatrix[1][1], camera.mViewMatrix[1][2] );
    float3 right = cross( up, toCamera );
    right = length( right ) > 1e-4 ? normalize( right ) : float3( 1.0, 0.0, 0.0 );

    float3 world = middle + right * corner.x * drop.mTop.w + up * corner.y * ( height + drop.mTop.w );
    DropVertex output;
    output.mPosition = CameraClipPosition( float4( world, 1.0 ), camera );
    output.mPlace = corner;
    output.mColor = float4( drop.mRadiance.rgb, drop.mBottom.w );
    output.mKind = drop.mRadiance.w;
    return output;
}
