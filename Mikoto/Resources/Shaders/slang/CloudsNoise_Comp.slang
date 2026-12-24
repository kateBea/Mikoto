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

// Bake the detail-erosion noise into a tiling 128^3 texture, once: r and g are low and high
// curled wisps ( inverted Alligator noise displaced by curl noise ), b and a low and high billows
// ( Alligator noise ). Nubis³ packs its erosion noise the same way.

#include "base/Alligator_Helpers.slang"
#include "Clouds_Common.slang"

static const uint kCloudNoiseSide = 128u;
static const int kCloudLowPeriod = 8;
static const int kCloudHighPeriod = 16;
static const int kCloudCurlPeriod = 4;
static const float kCloudCurlStrength = 0.45;

[shader( "compute" )]
[numthreads( kVolumeGroupSide, kVolumeGroupSide, kVolumeGroupSide )]
void main( uint3 voxel : SV_DispatchThreadID ) {
    if ( any( voxel >= kCloudNoiseSide ) ) {
        return;
    }

    float3 uv = ( float3( voxel ) + 0.5 ) / kCloudNoiseSide;
    float3 curl = CloudCurlNoise( uv * kCloudCurlPeriod, kCloudCurlPeriod ) * kCloudCurlStrength;

    float lowBillow = CloudAlligatorNoise( uv * kCloudLowPeriod, kCloudLowPeriod );
    float highBillow = CloudAlligatorNoise( uv * kCloudHighPeriod, kCloudHighPeriod );
    float lowWisp = 1 - CloudAlligatorNoise( uv * kCloudLowPeriod + curl, kCloudLowPeriod );
    float highWisp = 1 - CloudAlligatorNoise( uv * kCloudHighPeriod + curl * 2, kCloudHighPeriod );

    cloudVolumeOutputs[parameters.mOutput][voxel] = float4( lowWisp, highWisp, lowBillow, highBillow );
}
