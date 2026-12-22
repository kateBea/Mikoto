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

// Temporal upscaling of the near clouds. Each frame traces one pixel of every 4x4 block, another
// one each time, so 16 frames cover the whole image ( the scheme of Horizon Zero Dawn and of
// Frostnova's near clouds ). Every output pixel blends this frame's samples around it into its own
// history, by how close the nearest sample fell:
//
//   c = exp( -d^2 / ( 2 sigma^2 ) ),   blend = ( 1 - h ) c / mean( c )
//
// for a distance of d pixels and a history weight h. Over the 16 frames c averages to
// 2 pi sigma^2 / 16 ( the Gaussian's area over the block's ), so a pixel keeps its history for as
// long as the plain filter would.

#include "Clouds_History.slang"

static const int kCloudClipRadius = 1;
static const float kCloudSampleSigma = 0.7;// Pixels.
static const float kCloudTwoPi = 6.283185307179586;
static const float kCloudBlockPixels = float( kCloudNearBlock * kCloudNearBlock );
static const float kCloudSampleMean = kCloudTwoPi * kCloudSampleSigma * kCloudSampleSigma / kCloudBlockPixels;

// Every sample keeps at least this weight, so a pixel whose neighbours all sit at other depths
// still takes the closest match.
static const float kCloudMinimumDepthWeight = 1e-4;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    CloudsFrameData frame = LoadFrame();
    uint2 pixel = thread.xy;

    if ( any( pixel >= uint2( frame.mScreenSize ) ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float2 uv = ( float2( pixel ) + 0.5 ) / frame.mScreenSize;
    float depth = cloudImages2D[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
    float surface = CloudSurfaceDistance( frame, camera, uv, depth );

    // This frame's samples around the pixel, weighted by distance and by how well their surfaces match.
    float2 source = ( float2( pixel ) - float2( frame.mNearSample ) ) / float( kCloudNearBlock );
    int2 base = int2( floor( source ) );
    float2 fraction = source - float2( base );
    int2 lastTexel = int2( frame.mNearTraceSize ) - 1;

    float3 radiance = 0;
    float3 transmittance = 0;
    float totalWeight = 0;
    float distance = 0;
    float distanceWeight = 0;
    float closeness = 0;

    for ( int y = 0; y < kLinearFilterSide; ++y ) {
        for ( int x = 0; x < kLinearFilterSide; ++x ) {
            int2 tap = clamp( base + int2( x, y ), int2( 0 ), lastTexel );
            float4 cloud = cloudImages2D[parameters.mInput].Load( int3( tap, 0 ) );
            float4 cloudTransmittance = cloudImages2D[parameters.mInputMetadata].Load( int3( tap, 0 ) );
            float cloudDistance = LoadCloudDistance( cloud.a );
            float2 bilinear = lerp( 1 - fraction, fraction, float2( x, y ) );
            float depthWeight = CloudDepthWeight( LoadCloudDistance( cloudTransmittance.a ), surface );
            float weight = bilinear.x * bilinear.y * max( depthWeight, kCloudMinimumDepthWeight );

            // A neighbour's cloud may lie behind this pixel's foreground.
            if ( cloudDistance > surface ) {
                continue;
            }

            float2 offset = float2( pixel ) - float2( CloudNearSamplePixel( frame, uint2( tap ) ) );
            closeness = max( closeness, exp( -dot( offset, offset ) / ( 2 * kCloudSampleSigma * kCloudSampleSigma ) ) * depthWeight );

            radiance += cloud.rgb * weight;
            transmittance += cloudTransmittance.rgb * weight;
            totalWeight += weight;

            if ( cloudDistance > 0 ) {
                distance += cloudDistance * weight;
                distanceWeight += weight;
            }
        }
    }

    bool covered = totalWeight > 0;
    radiance = covered ? radiance / totalWeight : 0;
    transmittance = covered ? transmittance / totalWeight : 1;
    float meanDistance = distanceWeight > 0 ? distance / distanceWeight : -1;

    CloudHistory history = ReadCloudHistory( frame, uv, frame.mScreenSize, meanDistance, surface );

    if ( history.mValid ) {
        // The history is clipped to the samples around the pixel, so trails stay short.
        int2 center = clamp( int2( round( source ) ), int2( 0 ), lastTexel );
        float3 minimumRadiance = radiance;
        float3 maximumRadiance = radiance;
        float3 minimumTransmittance = transmittance;
        float3 maximumTransmittance = transmittance;

        for ( int y = -kCloudClipRadius; y <= kCloudClipRadius; ++y ) {
            for ( int x = -kCloudClipRadius; x <= kCloudClipRadius; ++x ) {
                int2 tap = clamp( center + int2( x, y ), int2( 0 ), lastTexel );
                float3 tapRadiance = cloudImages2D[parameters.mInput].Load( int3( tap, 0 ) ).rgb;
                float3 tapTransmittance = cloudImages2D[parameters.mInputMetadata].Load( int3( tap, 0 ) ).rgb;
                minimumRadiance = min( minimumRadiance, tapRadiance );
                maximumRadiance = max( maximumRadiance, tapRadiance );
                minimumTransmittance = min( minimumTransmittance, tapTransmittance );
                maximumTransmittance = max( maximumTransmittance, tapTransmittance );
            }
        }

        float blend = saturate( ( 1 - frame.mHistoryWeight ) * closeness / kCloudSampleMean );
        radiance = lerp( clamp( history.mRadiance, minimumRadiance, maximumRadiance ), radiance, blend );
        transmittance = lerp( clamp( history.mTransmittance, minimumTransmittance, maximumTransmittance ), transmittance, blend );
    }

    cloudOutputs[parameters.mOutput][pixel] = float4( radiance, StoreCloudDistance( meanDistance ) );
    cloudOutputs[parameters.mMetadata][pixel] = float4( transmittance, StoreCloudDistance( surface ) );
}
