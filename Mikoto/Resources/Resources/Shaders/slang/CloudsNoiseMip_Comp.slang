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

// Reduce a 3D cloud-noise level into its next mip. Coarser noise footprints help keep distant
// cloud detail from aliasing.

#include "base/Clouds_Helpers.slang"

static const uint kCloudMipGroupSide = 4;
static const uint kCloudMipFilterSide = 2;
static const uint kCloudMipFilterTaps = 8;

struct NoiseMipParameters {
    uint mInput;
    uint mOutput;
    uint mMip;
};

MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) cloudVolumeOutputs;
MKT_DECLARE_PUSH_CONSTANT( NoiseMipParameters, parameters );

// Reduce the preceding mip into a reusable scratch image. A graph transfer
// copies the initialized region into the destination level before it is read.
[shader( "compute" )]
[numthreads( kCloudMipGroupSide, kCloudMipGroupSide, kCloudMipGroupSide )]
void main( uint3 voxel : SV_DispatchThreadID ) {
    uint width;
    uint height;
    uint depth;
    cloudVolumeOutputs[parameters.mOutput].GetDimensions( width, height, depth );
    uint3 extent = uint3( width, height, depth ) >> ( parameters.mMip - 1 );
    if ( any( voxel >= extent ) ) {
        return;
    }
    float4 value = 0;
    for ( uint z = 0; z < kCloudMipFilterSide; ++z ) {
        for ( uint y = 0; y < kCloudMipFilterSide; ++y ) {
            for ( uint x = 0; x < kCloudMipFilterSide; ++x ) {
                value += cloudVolumes[parameters.mInput].Load( int4( voxel * kCloudMipFilterSide + uint3( x, y, z ), parameters.mMip - 1 ) );
            }
        }
    }
    cloudVolumeOutputs[parameters.mOutput][voxel] = value * ( 1.0 / float( kCloudMipFilterTaps ) );
}
