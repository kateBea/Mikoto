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

// Sharp shafts of sunlight. The grid's cells are several pixels wide, so light through leaves or bars blurs in it.
// This follows each view ray through the sun's shadow map and keeps the difference to what the grid has:
//
//   dL = sum( T S ( V - V_grid ) ds )
//
// S is the sun's scattered light without anything in its way and V its visibility, so where the grid is right
// already nothing is added.

#include "Fog_Common.slang"
#include "base/Noise_Helpers.slang"

struct Parameters {
    uint64_t mFrame;
    uint64_t mCamera;
    uint64_t mShadows;
    uint mShadowCount;
    uint mSun;
    uint mDepth;
    uint mOutput;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) imageOutputs;

static const uint kShaftSteps = 16;
static const float kShaftRange = 120.0;// metres; the shadow maps end there

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint width;
    uint height;
    imageOutputs[parameters.mOutput].GetDimensions( width, height );
    if ( any( thread.xy >= uint2( width, height ) ) ) {
        return;
    }

    FogFrame frame = LoadBufferValue<FogFrame>( parameters.mFrame, 0 );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float2 uv = ( float2( thread.xy ) + 0.5 ) / float2( width, height );
    CameraRay ray = GetCameraRay( camera, uv );

    uint depthWidth;
    uint depthHeight;
    textures[parameters.mDepth].GetDimensions( depthWidth, depthHeight );
    float depth = textures[parameters.mDepth].Load( int3( int2( uv * float2( depthWidth, depthHeight ) ), 0 ) ).r;
    float distance = frame.mAir.mRange.y;

    if ( depth < 1.0 ) {
        float3 view = CameraViewFromDepth( camera, float2( uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0 ), depth );
        distance = camera.mProjection[3][3] != 0.0 ? abs( view.z ) : length( view );
    }

    LightInfo sun;
    float3 difference = float3( 0.0 );

    if ( FindShadowedSun( camera, ray.mOrigin, sun ) ) {
        float range = min( min( distance, kShaftRange ), frame.mAir.mRange.x );
        float noise = InterleavedGradientNoise( float2( thread.xy ), frame.mAnimatesNoise != 0 ? frame.mFrameIndex : 0 );
        SamplerState sampler = airSamplers[frame.mAir.mSampler];

        // Steps grow with the distance, as the grid's slices do.
        for ( uint step = 0; step < kShaftSteps; ++step ) {
            float begin = float( step ) / float( kShaftSteps );
            float end = float( step + 1 ) / float( kShaftSteps );
            float middle = lerp( begin, end, noise );
            float along = range * middle * middle;
            float length = range * ( end * end - begin * begin );

            float4 scattered = volumes[parameters.mSun].SampleLevel( sampler, float3( uv, GetFogSlice( frame.mAir, along ) / float( frame.mAir.mGrid.z ) ), 0.0 );
            float visibility = MediumGeometryVisibility( sun, ray.mOrigin + along * ray.mDirection, camera, parameters.mShadows, parameters.mShadowCount );
            difference += ReadFog( frame.mAir, uv, along ).mTransmittance * scattered.rgb * ( visibility - scattered.a ) * length;
        }
    }

    imageOutputs[parameters.mOutput][thread.xy] = float4( difference, distance );
}
