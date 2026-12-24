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
// HDR before tone mapping: radiance + scene * transmittance. Aerial perspective is applied here at
// the cloud's mean distance, unless the trace applied it per segment; local fog is applied at the
// mean distance. Near and far clouds traced apart come together here, near over far:
//
//   L = L_near + T_near L_far,   T = T_near T_far

#include "base/Fog_Helpers.slang"
#include "Clouds_Common.slang"

static const uint kCloudAerialAtMeanDistance = 0u;
static const int kCloudCubicTaps = 4;// Catmull-Rom's taps per axis, from one before the pixel.

struct CloudLayer {
    float3 mRadiance;
    float3 mTransmittance;
    float mDistance;// Mean cloud distance in metres, not positive without a cloud.
};

CloudLayer EmptyCloudLayer() {
    CloudLayer layer;
    layer.mRadiance = 0;
    layer.mTransmittance = 1;
    layer.mDistance = -1;

    return layer;
}

CloudLayer LoadCloudLayer( uint radiance, uint transmittance, uint2 pixel ) {
    float4 cloud = cloudImages2D[radiance].Load( int3( pixel, 0 ) );

    CloudLayer layer;
    layer.mRadiance = cloud.rgb;
    layer.mTransmittance = cloudImages2D[transmittance].Load( int3( pixel, 0 ) ).rgb;
    layer.mDistance = LoadCloudDistance( cloud.a );

    return layer;
}

// Upsampling to the screen. Where every sample around the pixel sits at its depth, a Catmull-Rom
// filter keeps the edges a bilinear one softens, clipped to the four nearest samples so its
// negative lobes don't ring. At silhouettes the bilinear weights are multiplied by the depth
// weight instead, so clouds do not bleed over the foreground.
CloudLayer UpsampleClouds( CloudsFrameData frame, float2 uv, float surface ) {
    float2 source = uv * frame.mTraceSize - 0.5;
    int2 base = int2( floor( source ) );
    float2 fraction = frac( source );
    float2 cubic[kCloudCubicTaps];
    CloudCatmullRomWeights( fraction, cubic[0], cubic[1], cubic[2], cubic[3] );

    float3 radiance = 0;
    float3 transmittance = 0;
    float distance = 0;
    float distanceWeight = 0;
    float totalWeight = 0;

    float3 sharpRadiance = 0;
    float3 sharpTransmittance = 0;
    float3 minimumRadiance = 1e20;
    float3 maximumRadiance = 0;
    float3 minimumTransmittance = 1;
    float3 maximumTransmittance = 0;
    float sharpness = 1;

    for ( int y = 0; y < kCloudCubicTaps; ++y ) {
        for ( int x = 0; x < kCloudCubicTaps; ++x ) {
            int2 offset = int2( x, y ) - 1;
            int2 tap = clamp( base + offset, int2( 0 ), int2( frame.mTraceSize ) - 1 );
            float4 cloud = cloudImages2D[parameters.mHistory].Load( int3( tap, 0 ) );
            float4 cloudTransmittance = cloudImages2D[parameters.mHistoryMetadata].Load( int3( tap, 0 ) );
            float cloudDistance = LoadCloudDistance( cloud.a );
            float depthWeight = CloudDepthWeight( LoadCloudDistance( cloudTransmittance.a ), surface );

            // A neighbour's cloud may lie behind this pixel's foreground.
            if ( cloudDistance > surface && surface < frame.mMaxDistance ) {
                depthWeight = 0;
            }

            float sharpWeight = cubic[x].x * cubic[y].y;
            sharpRadiance += cloud.rgb * sharpWeight;
            sharpTransmittance += cloudTransmittance.rgb * sharpWeight;
            sharpness = min( sharpness, depthWeight );

            if ( any( offset < 0 ) || any( offset > 1 ) ) {
                continue;
            }

            float2 bilinear = lerp( 1 - fraction, fraction, float2( offset ) );
            float weight = bilinear.x * bilinear.y * depthWeight;
            radiance += cloud.rgb * weight;
            transmittance += cloudTransmittance.rgb * weight;
            totalWeight += weight;

            minimumRadiance = min( minimumRadiance, cloud.rgb );
            maximumRadiance = max( maximumRadiance, cloud.rgb );
            minimumTransmittance = min( minimumTransmittance, cloudTransmittance.rgb );
            maximumTransmittance = max( maximumTransmittance, cloudTransmittance.rgb );

            if ( cloudDistance > 0 ) {
                distance += cloudDistance * weight;
                distanceWeight += weight;
            }
        }
    }

    if ( totalWeight < kCloudEpsilon ) {
        return EmptyCloudLayer();
    }

    CloudLayer layer;
    layer.mRadiance = lerp( radiance / totalWeight, clamp( sharpRadiance, minimumRadiance, maximumRadiance ), sharpness );
    layer.mTransmittance = lerp( transmittance / totalWeight, clamp( sharpTransmittance, minimumTransmittance, maximumTransmittance ), sharpness );
    layer.mDistance = distanceWeight > kCloudEpsilon ? distance / distanceWeight : -1;

    return layer;
}

// The air in front of the cloud dims it and fills in the background it hides.
void ApplyCloudAir( CloudsFrameData frame, float2 uv, inout CloudLayer layer ) {
    if ( layer.mDistance <= 0 ) {
        return;
    }

    if ( frame.mAerialEnabled != 0 && frame.mAerialModel == kCloudAerialAtMeanDistance ) {
        float3 air;
        float3 airTransmittance;
        CloudAerialPerspective( frame, uv, layer.mDistance, air, airTransmittance );
        layer.mRadiance = layer.mRadiance * airTransmittance + air * ( 1 - layer.mTransmittance );
    }

    if ( frame.mFogFrame != 0 ) {
        FogFrameData fog = LoadBufferValue<FogFrameData>( frame.mFogFrame, 0 );
        float3 fogLight;
        float3 fogTransmittance;
        ReadIntegratedFog( cloudImages2D[frame.mFogRadiance], cloudImages2D[frame.mFogTransmittance], cloudSamplers[frame.mFogSampler],
            uv, layer.mDistance, fog, fogLight, fogTransmittance );
        layer.mRadiance = layer.mRadiance * fogTransmittance + fogLight * ( 1 - layer.mTransmittance );
    }
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    CloudsFrameData frame = LoadFrame();
    uint2 pixel = thread.xy;

    if ( any( pixel >= uint2( frame.mScreenSize ) ) ) {
        return;
    }

    float2 uv = ( float2( pixel ) + 0.5 ) / frame.mScreenSize;
    float4 scene = cloudImages2D[parameters.mInput].Load( int3( pixel, 0 ) );
    CloudLayer clouds;

    if ( all( frame.mTraceSize == frame.mScreenSize ) ) {
        clouds = LoadCloudLayer( parameters.mHistory, parameters.mHistoryMetadata, pixel );
    }
    else {
        CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
        float depth = cloudImages2D[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
        clouds = UpsampleClouds( frame, uv, CloudSurfaceDistance( frame, camera, uv, depth ) );
    }

    // A debug view is traced whole by the far layer.
    if ( frame.mDebugView != 0 ) {
        cloudOutputs[parameters.mOutput][pixel] = float4( clouds.mRadiance, scene.a );
        return;
    }

    ApplyCloudAir( frame, uv, clouds );

    if ( HasNearCloudLayer( frame ) ) {
        CloudLayer near = LoadCloudLayer( parameters.mNear, parameters.mNearMetadata, pixel );
        ApplyCloudAir( frame, uv, near );
        clouds.mRadiance = near.mRadiance + near.mTransmittance * clouds.mRadiance;
        clouds.mTransmittance *= near.mTransmittance;
    }

    cloudOutputs[parameters.mOutput][pixel] = float4( clouds.mRadiance + scene.rgb * clouds.mTransmittance, scene.a );
}
