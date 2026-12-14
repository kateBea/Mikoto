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

// Bake the tiling 512^2 weather map, once: r regional coverage, g cloud form, b cloud-top height,
// a base. Each channel is domain-warped fBm with its own offset, so the channels vary
// independently and the map tiles under a moving cloud without seams.

#include "base/Clouds_Noise.slang"
#include "Clouds_Common.slang"

static const uint kCloudWeatherSide = 512u;
static const int kCloudWeatherWarpPeriod = 4;
static const float kCloudWeatherWarp = 0.14;
static const float2 kCloudWeatherWarpOffsets = float2( 0.37, 0.83 );
static const float kCloudWeatherWarpShift = 1.7;
static const float kCloudWeatherSlice = 0.31;// A fixed z slice of the 3D fBm.

static const float3 kCloudFormOffset = float3( 0.27, 0.61, 0.19 );
static const float3 kCloudHeightOffset = float3( 0.71, 0.13, 0.53 );
static const float3 kCloudBaseOffset = float3( 0.43, 0.29, 0.79 );

// fBm sits mostly in [ 0.3, 0.7 ]: stretch that range to [ 0, 1 ].
static const float2 kCloudWeatherRange = float2( 0.3, 0.4 );// Start, width.

float CloudWeatherChannel( float3 p, int period ) {
    return saturate( ( CloudPerlinFbm( p, period ) - kCloudWeatherRange.x ) / kCloudWeatherRange.y );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= kCloudWeatherSide ) ) {
        return;
    }

    float2 uv = ( float2( thread.xy ) + 0.5 ) / kCloudWeatherSide;
    float2 warp = float2( CloudPerlinGradientNoise( float3( uv * kCloudWeatherWarpPeriod, kCloudWeatherWarpOffsets.x ), kCloudWeatherWarpPeriod ),
                      CloudPerlinGradientNoise( float3( uv * kCloudWeatherWarpPeriod + kCloudWeatherWarpShift, kCloudWeatherWarpOffsets.y ), kCloudWeatherWarpPeriod ) ) - 0.5;
    float3 p = float3( uv + warp * kCloudWeatherWarp, kCloudWeatherSlice );

    float coverage = CloudWeatherChannel( p, 4 );
    float form = CloudWeatherChannel( p + kCloudFormOffset, 2 );
    float height = CloudWeatherChannel( p + kCloudHeightOffset, 4 );
    float base = CloudPerlinFbm( p + kCloudBaseOffset, 2 );

    cloudOutputs[parameters.mOutput][thread.xy] = float4( coverage, form, height, base );
}
