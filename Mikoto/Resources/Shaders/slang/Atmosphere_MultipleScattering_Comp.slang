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

// Estimate light returning from other directions through the atmosphere. This LUT supplies the
// multiple-scattering contribution used by later sky integrations.

#define MKT_ATMOSPHERE_MULTIPLE_SCATTERING
#include "Atmosphere_Common.slang"

// One workgroup integrates the 64 directions for one LUT texel, then reduces
// their radiance and scattering fractions in shared memory.
// Storage format 2 is rgba16f, matching the frame graph texture.
typedef RWTexture2D<float4, 0, 2> AtmosphereStorageImage;
MKT_DECLARE_TEXTURE_UAV( AtmosphereStorageImage ) outputLut;

groupshared float3 radiance[kAtmosMultipleDirectionCount];
groupshared float3 fraction[kAtmosMultipleDirectionCount];

[shader( "compute" )]
[numthreads( kAtmosMultipleDirectionCount, 1, 1 )]
void main( uint3 group : SV_GroupID, uint index : SV_GroupIndex ) {
    AtmosphereData a = Atmosphere();
    AtmosIntegration sample = AtmosIntegrateMultipleDirection( a, group.xy, index );

    radiance[index] = sample.mRadiance;
    fraction[index] = sample.mScatteringFraction;
    GroupMemoryBarrierWithGroupSync();

    for ( uint stride = kAtmosMultipleDirectionCount / 2; stride > 0; stride /= 2 ) {
        if ( index < stride ) {
            radiance[index] += radiance[index + stride];
            fraction[index] += fraction[index + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if ( index == 0 ) {
        outputLut[parameters.mOutput][group.xy] = float4( AtmosSumMultipleScattering( radiance[0], fraction[0] ), 1 );
    }
}
