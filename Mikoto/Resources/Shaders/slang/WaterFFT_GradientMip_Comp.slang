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

#include "base/Memory_Helpers.slang"
#include "base/WaterFFT_Helpers.slang"

struct WaterFftGradientMipParameters {
    RWBufferReference<float4> mGradients;
    RWBufferReference<float4> mDisplacement;
    uint mDisplacementSourceOffset;
    uint mDisplacementTargetOffset;
    uint mSourceOffset;
    uint mTargetOffset;
    uint mSourceResolution;
    uint mTargetResolution;
};

MKT_DECLARE_PUSH_CONSTANT( WaterFftGradientMipParameters, parameters );

[shader( "compute" )]
[numthreads( kWaterFftTile, kWaterFftTile, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread.xy >= parameters.mTargetResolution ) ) {
        return;
    }

    // Keep source and destination levels in disjoint ranges of the same patch.
    // Each graph pass exposes one completed level to the following reduction.
    uint2 source = thread.xy * 2;
    float4 displacement = 0;
    for ( uint tap = 0; tap < kWaterFftMipReductionSamples; ++tap ) {
        uint2 coordinate = source + uint2( tap & 1, tap >> 1 );
        displacement += parameters.mDisplacement[parameters.mDisplacementSourceOffset +
            coordinate.y * parameters.mSourceResolution + coordinate.x] / kWaterFftMipReductionSamples;
    }
    parameters.mDisplacement[parameters.mDisplacementTargetOffset +
        thread.y * parameters.mTargetResolution + thread.x] = displacement;
    uint destination = parameters.mTargetOffset +
        ( thread.y * parameters.mTargetResolution + thread.x ) * kWaterFftGradientComponents;
    for ( uint component = 0; component < kWaterFftGradientComponents; ++component ) {
        float4 mean = 0;
        for ( uint tap = 0; tap < kWaterFftMipReductionSamples; ++tap ) {
            uint2 coordinate = source + uint2( tap & 1, tap >> 1 );
            uint index = parameters.mSourceOffset +
                ( coordinate.y * parameters.mSourceResolution + coordinate.x ) * kWaterFftGradientComponents + component;
            mean += parameters.mGradients[index] / kWaterFftMipReductionSamples;
        }
        parameters.mGradients[destination + component] = mean;
    }
}
