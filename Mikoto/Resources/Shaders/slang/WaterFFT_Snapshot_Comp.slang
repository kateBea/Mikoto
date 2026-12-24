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

// Packs one filtered displacement level of every FFT patch for the CPU ( buoyancy ). Record 0
// is a header naming the frame ( sequence ) and the patch count; patch p's level follows as
// resolution^2 records, row-major. The CPU matches the sequence to the patch layout it
// recorded for that frame ( WaterWorld::PublishSnapshot ).

#include "base/Memory_Helpers.slang"
#include "base/WaterFFT_Helpers.slang"

static const uint kWaterSnapshotHeaderRecords = 1;

struct WaterFftSnapshotParameters {
    BufferReference<float4> mDisplacement;
    BufferReference<float4> mGradients;
    RWBufferReference<float4> mSnapshot;
    uint mLevelOffset; // Samples before the level inside one patch's mip chain.
    uint mResolution;  // Samples per side of the level.
    uint mPatchCount;
    uint mSequence;
};

MKT_DECLARE_PUSH_CONSTANT( WaterFftSnapshotParameters, parameters );

[shader( "compute" )]
[numthreads( kWaterFftTile, kWaterFftTile, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint patch = thread.z;
    if ( any( thread.xy >= parameters.mResolution ) || patch >= parameters.mPatchCount ) {
        return;
    }

    if ( all( thread == 0 ) ) {
        parameters.mSnapshot[0] = asfloat( uint4( parameters.mSequence, parameters.mPatchCount, parameters.mResolution, 0 ) );
    }

    // Each patch owns a full mip chain of kWaterFftGradientSampleCount samples.
    uint sample = thread.y * parameters.mResolution + thread.x;
    uint source = patch * kWaterFftGradientSampleCount + parameters.mLevelOffset + sample;
    uint destination = kWaterSnapshotHeaderRecords + patch * parameters.mResolution * parameters.mResolution + sample;
    // The foam comes along in w ( the last gradient record's free channel ).
    float foam = parameters.mGradients[source * kWaterFftGradientComponents + 2].w;
    parameters.mSnapshot[destination] = float4( parameters.mDisplacement[source].xyz, foam );
}
