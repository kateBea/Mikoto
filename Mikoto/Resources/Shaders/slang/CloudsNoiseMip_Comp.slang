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

// Box-filter one level of the detail noise into the next: each texel averages its 2x2x2
// parents. The result goes to a scratch image, which a graph copy moves into the mip.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

static const uint kCloudMipGroupSide = 4u;
static const uint kCloudMipFilterSide = 2u;
static const float kCloudMipFilterWeight = 1.0 / 8.0;

struct CloudNoiseMipParameters {
    uint mInput;
    uint mOutput;
    uint mMip;
};

MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) cloudNoise;
MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) cloudNoiseOutputs;
MKT_DECLARE_PUSH_CONSTANT( CloudNoiseMipParameters, parameters );

[shader( "compute" )]
[numthreads( kCloudMipGroupSide, kCloudMipGroupSide, kCloudMipGroupSide )]
void main( uint3 voxel : SV_DispatchThreadID ) {
    // The scratch image is the size of mip 1; deeper mips use its corner.
    uint3 size;
    cloudNoiseOutputs[parameters.mOutput].GetDimensions( size.x, size.y, size.z );
    uint3 extent = size >> ( parameters.mMip - 1 );

    if ( any( voxel >= extent ) ) {
        return;
    }

    float4 value = 0;

    for ( uint z = 0; z < kCloudMipFilterSide; ++z ) {
        for ( uint y = 0; y < kCloudMipFilterSide; ++y ) {
            for ( uint x = 0; x < kCloudMipFilterSide; ++x ) {
                int3 parent = int3( voxel * kCloudMipFilterSide + uint3( x, y, z ) );
                value += cloudNoise[parameters.mInput].Load( int4( parent, int( parameters.mMip ) - 1 ) );
            }
        }
    }

    cloudNoiseOutputs[parameters.mOutput][voxel] = value * kCloudMipFilterWeight;
}
