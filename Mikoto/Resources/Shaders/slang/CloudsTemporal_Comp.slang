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

// Temporal filter of the jittered march, at the trace's own resolution. The reprojected history is
// clipped to the current 3x3 neighbourhood to keep trails short, then blended in.

#include "Clouds_History.slang"

static const int kCloudClipRadius = 1;

// The group's neighbourhood is loaded once into shared memory: nine taps of two images per pixel
// would otherwise dominate this bandwidth-bound pass.
static const uint kCloudTileWidth = kImageGroupWidth + 2 * kCloudClipRadius;
static const uint kCloudTileHeight = kImageGroupHeight + 2 * kCloudClipRadius;
static const uint kCloudTileTexels = kCloudTileWidth * kCloudTileHeight;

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

    float2 uv = ( float2( pixel ) + 0.5 ) / frame.mTraceSize;
    CloudHistory history = ReadCloudHistory( frame, uv, frame.mTraceSize, LoadCloudDistance( current.a ), LoadCloudDistance( transmittance.a ) );

    if ( history.mValid ) {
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

        radiance = lerp( current.rgb, clamp( history.mRadiance, minimumRadiance, maximumRadiance ), frame.mHistoryWeight );
        resultTransmittance = lerp( transmittance.rgb, clamp( history.mTransmittance, minimumTransmittance, maximumTransmittance ), frame.mHistoryWeight );
    }

    // History at a moving edge must not bring back the bright sky behind a ray the current frame
    // already resolved as opaque.
    if ( all( transmittance.rgb == 0 ) ) {
        resultTransmittance = 0;
    }

    cloudOutputs[parameters.mOutput][pixel] = float4( radiance, current.a );
    cloudOutputs[parameters.mMetadata][pixel] = float4( resultTransmittance, transmittance.a );
}
