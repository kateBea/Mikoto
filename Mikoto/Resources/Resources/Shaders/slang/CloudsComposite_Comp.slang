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

// Upsample the filtered clouds to full resolution and composite them over the scene, in linear
// HDR before tone mapping: radiance + scene * transmittance. Bilinear weights are multiplied by a
// depth weight so half-resolution clouds do not bleed over foreground silhouettes. Aerial
// perspective is applied here at the cloud's mean distance, unless the trace applied it per
// segment; local fog is applied at the mean distance.

#include "base/Fog_Helpers.slang"
#include "Clouds_Common.slang"

// Depth weight exp( -| d_sample - d_pixel | / max( 1 m, 1% of d_pixel ) ).
static const float kCloudDepthWeightMetres = 1.0;
static const float kCloudDepthWeightFraction = 0.01;
static const uint kCloudAerialAtMeanDistance = 0u;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    CloudsFrameData frame = LoadFrame();
    uint2 pixel = thread.xy;

    if ( any( pixel >= uint2( frame.mScreenSize ) ) ) {
        return;
    }

    float2 uv = ( float2( pixel ) + 0.5 ) / frame.mScreenSize;
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float4 scene = cloudImages2D[parameters.mInput].Load( int3( pixel, 0 ) );
    float depth = cloudImages2D[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
    float surface = CloudSurfaceDistance( frame, camera, uv, depth );

    float2 source = uv * frame.mTraceSize - 0.5;
    int2 base = int2( floor( source ) );
    float2 fraction = frac( source );

    float3 radiance = 0;
    float3 transmittance = 0;
    float distance = 0;
    float distanceWeight = 0;
    float totalWeight = 0;

    for ( int y = 0; y < kLinearFilterSide; ++y ) {
        for ( int x = 0; x < kLinearFilterSide; ++x ) {
            int2 tap = clamp( base + int2( x, y ), int2( 0 ), int2( frame.mTraceSize ) - 1 );
            float4 cloud = cloudImages2D[parameters.mHistory].Load( int3( tap, 0 ) );
            float4 cloudTransmittance = cloudImages2D[parameters.mHistoryMetadata].Load( int3( tap, 0 ) );
            float2 bilinear = lerp( 1 - fraction, fraction, float2( x, y ) );
            float depthWeight = exp( -abs( cloudTransmittance.a - surface ) / max( kCloudDepthWeightMetres, surface * kCloudDepthWeightFraction ) );
            float weight = bilinear.x * bilinear.y * depthWeight;

            // A neighbour's cloud may lie behind this pixel's foreground.
            if ( cloud.a > surface && surface < frame.mMaxDistance ) {
                weight = 0;
            }

            radiance += cloud.rgb * weight;
            transmittance += cloudTransmittance.rgb * weight;
            totalWeight += weight;

            if ( cloud.a > 0 ) {
                distance += cloud.a * weight;
                distanceWeight += weight;
            }
        }
    }

    if ( totalWeight < kCloudEpsilon ) {
        cloudOutputs[parameters.mOutput][pixel] = scene;
        return;
    }

    radiance /= totalWeight;
    transmittance /= totalWeight;

    if ( frame.mDebugView != 0 ) {
        cloudOutputs[parameters.mOutput][pixel] = float4( radiance, scene.a );
        return;
    }

    if ( distanceWeight > kCloudEpsilon ) {
        float meanDistance = distance / distanceWeight;

        // The air in front of the cloud dims it and fills in the background it hides.
        if ( frame.mAerialEnabled != 0 && frame.mAerialModel == kCloudAerialAtMeanDistance ) {
            float3 air;
            float3 airTransmittance;
            CloudAerialPerspective( frame, uv, meanDistance, air, airTransmittance );
            radiance = radiance * airTransmittance + air * ( 1 - transmittance );
        }

        if ( frame.mFogFrame != 0 ) {
            FogFrameData fog = LoadBufferValue<FogFrameData>( frame.mFogFrame, 0 );
            float3 fogLight;
            float3 fogTransmittance;
            ReadIntegratedFog( cloudImages2D[frame.mFogRadiance], cloudImages2D[frame.mFogTransmittance], cloudSamplers[frame.mFogSampler],
                uv, meanDistance, fog, fogLight, fogTransmittance );
            radiance = radiance * fogTransmittance + fogLight * ( 1 - transmittance );
        }
    }

    cloudOutputs[parameters.mOutput][pixel] = float4( radiance + scene.rgb * transmittance, scene.a );
}
