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

// Accumulate the trace over frames. A cloud point moves with its cloud's wind as well as with the
// camera, so history is reprojected from the point's position one frame ago. History is rejected
// when the cloud distance or the occluder distance changed, and otherwise clipped to the current
// 3x3 neighbourhood to keep trails short.

#include "Clouds_Common.slang"

static const int kCloudClipRadius = 1;

// The group's neighbourhood is loaded once into shared memory: nine taps of two RGBA32F images
// per pixel would otherwise dominate this bandwidth-bound pass.
static const uint kCloudTileWidth = kImageGroupWidth + 2 * kCloudClipRadius;
static const uint kCloudTileHeight = kImageGroupHeight + 2 * kCloudClipRadius;
static const uint kCloudTileTexels = kCloudTileWidth * kCloudTileHeight;

// The history's cloud distance must match within 8 steps or 15% of the distance; the occluder's
// within 2 metres or 2%. The mean cloud distance of a jittered march varies by about a step per
// frame, and a step grows with the ray's length through a sky layer: a tighter tolerance threw
// away the history of every moving view and left the raw noise on screen.
static const float kCloudDistanceToleranceSteps = 8.0;
static const float kCloudDistanceTolerance = 0.15;
static const float kCloudOccluderToleranceMetres = 2.0;
static const float kCloudOccluderTolerance = 0.02;

// Catmull-Rom history reads. A bilinear read blurs the history a little every frame, and over the
// ~10 frames the filter keeps, cloud edges went soft. The 4x4 Catmull-Rom kernel is folded into
// nine bilinear taps by merging the two middle weights of each axis ( Jimenez, "Filmic SMAA",
// SIGGRAPH 2016; Pettineo's 9-tap version: https://gist.github.com/TheRealMJP/c83b8c0f46b63f3a88a5986f4fa982b1 ).
float3 CloudCatmullRom( uint texture, SamplerState linearSampler, float2 uv, float2 size ) {
    float2 position = uv * size;
    float2 center = floor( position - 0.5 ) + 0.5;
    float2 f = position - center;

    // Catmull-Rom weights of the four texels around the sample, per axis.
    float2 w0 = f * ( -0.5 + f * ( 1.0 - 0.5 * f ) );
    float2 w1 = 1.0 + f * f * ( -2.5 + 1.5 * f );
    float2 w2 = f * ( 0.5 + f * ( 2.0 - 1.5 * f ) );
    float2 w3 = f * f * ( -0.5 + 0.5 * f );

    // The middle pair becomes one bilinear tap placed between them by their weights.
    float2 w12 = w1 + w2;
    float2 p0 = ( center - 1 ) / size;
    float2 p12 = ( center + w2 / w12 ) / size;
    float2 p3 = ( center + 2 ) / size;

    float3 result = 0;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p0.x, p0.y ), 0 ).rgb * w0.x * w0.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p12.x, p0.y ), 0 ).rgb * w12.x * w0.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p3.x, p0.y ), 0 ).rgb * w3.x * w0.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p0.x, p12.y ), 0 ).rgb * w0.x * w12.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p12.x, p12.y ), 0 ).rgb * w12.x * w12.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p3.x, p12.y ), 0 ).rgb * w3.x * w12.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p0.x, p3.y ), 0 ).rgb * w0.x * w3.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p12.x, p3.y ), 0 ).rgb * w12.x * w3.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p3.x, p3.y ), 0 ).rgb * w3.x * w3.y;

    // The negative lobes can undershoot at hard edges.
    return max( result, 0 );
}

groupshared float3 gRadiance[kCloudTileTexels];
groupshared float3 gTransmittance[kCloudTileTexels];

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 groupThread : SV_GroupThreadID, uint groupIndex : SV_GroupIndex ) {
    CloudsFrameData frame = LoadFrame();

    // Edge texels clamp to the image.
    int2 tileOrigin = int2( group.xy * uint2( kImageGroupWidth, kImageGroupHeight ) ) - kCloudClipRadius;
    int2 lastTexel = int2( frame.mTraceSize ) - 1;

    for ( uint index = groupIndex; index < kCloudTileTexels; index += kImageGroupWidth * kImageGroupHeight ) {
        int2 texel = clamp( tileOrigin + int2( index % kCloudTileWidth, index / kCloudTileWidth ), int2( 0 ), lastTexel );
        gRadiance[index] = cloudImages2D[parameters.mInput].Load( int3( texel, 0 ) ).rgb;
        gTransmittance[index] = cloudImages2D[parameters.mInputMetadata].Load( int3( texel, 0 ) ).rgb;
    }

    GroupMemoryBarrierWithGroupSync();

    uint2 pixel = thread.xy;

    if ( any( pixel >= uint2( frame.mTraceSize ) ) ) {
        return;
    }

    float4 current = cloudImages2D[parameters.mInput].Load( int3( pixel, 0 ) );
    float4 transmittance = cloudImages2D[parameters.mInputMetadata].Load( int3( pixel, 0 ) );
    float3 radiance = current.rgb;
    float3 resultTransmittance = transmittance.rgb;

    if ( frame.mHistoryValid != 0 && frame.mDebugView == 0 && current.a > 0 ) {
        CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
        float2 uv = ( float2( pixel ) + 0.5 ) / frame.mTraceSize;
        float3 origin;
        float3 direction;
        CloudCameraRay( camera, uv, origin, direction );
        float3 position = origin + direction * current.a;

        // Undo the containing cloud's wind before projecting into the previous camera.
        float3 velocity = 0;

        for ( uint index = 0; index < frame.mCloudCount; ++index ) {
            CloudRecord cloud = LoadCloud( frame, index );

            if ( all( abs( CloudLocalPosition( cloud, position ) ) <= 0.5 ) ) {
                velocity = cloud.mWind.xyz;
                break;
            }
        }

        float3 previous = position - velocity * frame.mElapsed;
        float4 clip = mul( frame.mPreviousViewProjection, float4( previous, 1 ) );
        float2 previousUv = float2( clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5 );

        if ( clip.w > 0 && all( previousUv >= 0 ) && all( previousUv <= 1 ) ) {
            SamplerState linearSampler = cloudSamplers[frame.mClampSampler];
            // Colours read sharp; the distances in alpha stay bilinear, since sharpening a jump in
            // distance would invent distances that are on neither side.
            float4 history = cloudImages2D[parameters.mHistory].SampleLevel( linearSampler, previousUv, 0 );
            float4 historyTransmittance = cloudImages2D[parameters.mHistoryMetadata].SampleLevel( linearSampler, previousUv, 0 );
            history.rgb = CloudCatmullRom( parameters.mHistory, linearSampler, previousUv, frame.mTraceSize );
            historyTransmittance.rgb = saturate( CloudCatmullRom( parameters.mHistoryMetadata, linearSampler, previousUv, frame.mTraceSize ) );

            float expected = length( previous - frame.mPreviousCamera.xyz );
            float tolerance = max( frame.mStepLength * kCloudDistanceToleranceSteps, current.a * kCloudDistanceTolerance );
            bool sameCloud = history.a > 0 && abs( history.a - expected ) < tolerance;
            bool sameOccluder = abs( historyTransmittance.a - transmittance.a ) < max( kCloudOccluderToleranceMetres, transmittance.a * kCloudOccluderTolerance );

            if ( sameCloud && sameOccluder ) {
                float3 minimumRadiance = current.rgb;
                float3 maximumRadiance = current.rgb;
                float3 minimumTransmittance = transmittance.rgb;
                float3 maximumTransmittance = transmittance.rgb;

                for ( int y = -kCloudClipRadius; y <= kCloudClipRadius; ++y ) {
                    for ( int x = -kCloudClipRadius; x <= kCloudClipRadius; ++x ) {
                        uint2 tap = uint2( int2( groupThread.xy ) + int2( x, y ) + kCloudClipRadius );
                        uint tapIndex = tap.y * kCloudTileWidth + tap.x;
                        minimumRadiance = min( minimumRadiance, gRadiance[tapIndex] );
                        maximumRadiance = max( maximumRadiance, gRadiance[tapIndex] );
                        minimumTransmittance = min( minimumTransmittance, gTransmittance[tapIndex] );
                        maximumTransmittance = max( maximumTransmittance, gTransmittance[tapIndex] );
                    }
                }

                radiance = lerp( current.rgb, clamp( history.rgb, minimumRadiance, maximumRadiance ), frame.mHistoryWeight );
                resultTransmittance = lerp( transmittance.rgb, clamp( historyTransmittance.rgb, minimumTransmittance, maximumTransmittance ), frame.mHistoryWeight );
            }
        }
    }

    // History at a moving edge must not bring back the bright sky behind a ray the current frame
    // already resolved as opaque.
    if ( all( transmittance.rgb == 0 ) ) {
        resultTransmittance = 0;
    }

    cloudOutputs[parameters.mOutput][pixel] = float4( radiance, current.a );
    cloudOutputs[parameters.mMetadata][pixel] = float4( resultTransmittance, transmittance.a );
}
