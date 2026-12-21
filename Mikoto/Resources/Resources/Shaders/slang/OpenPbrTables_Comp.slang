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

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

// Unpacks one of OpenPBR's tables ( OpenPbrTablesModule ) from the buffer of floats into its
// texture. Entries lie with the contiguous axis first, so entry ( x, y, z ) is at
// ( ( z * height + y ) * width + x ) * channels: the texture's x, y and z.
struct Parameters {
    uint mSource;
    uint mOffset;  // in floats
    uint mChannels;// 1, or 3 for the fuzz LTC coefficients
    uint mOutput;
    uint3 mSize;
    uint mVolume;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_STRUCTURED_SRV tableSources;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) planeOutputs;
MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) volumeOutputs;

static const uint OpenPbrTablesGroupSize = 4;
static const uint BytesPerFloat = 4;

[shader( "compute" )]
[numthreads( OpenPbrTablesGroupSize, OpenPbrTablesGroupSize, OpenPbrTablesGroupSize )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( any( thread >= parameters.mSize ) ) {
        return;
    }

    ByteAddressBuffer source = tableSources[parameters.mSource];
    uint entry = ( thread.z * parameters.mSize.y + thread.y ) * parameters.mSize.x + thread.x;
    uint first = parameters.mOffset + entry * parameters.mChannels;

    float4 value = float4( 0, 0, 0, 1 );
    for ( uint channel = 0; channel < parameters.mChannels; ++channel ) {
        value[channel] = asfloat( source.Load( ( first + channel ) * BytesPerFloat ) );
    }

    if ( parameters.mVolume != 0 ) {
        volumeOutputs[parameters.mOutput][thread] = value;
    }
    else {
        planeOutputs[parameters.mOutput][thread.xy] = value;
    }
}
