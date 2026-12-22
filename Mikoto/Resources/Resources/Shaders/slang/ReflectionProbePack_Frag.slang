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

// Flattens a reflection probe's cube into its atlas, to be read back and saved. Every texel is a
// cube texel at its centre; the smallest mips repeat theirs over their 4 x 4 cells.

#include "base/ReflectionProbe_Helpers.slang"
#include "base/ReflectionProbeAtlas_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( AtlasParams, parameters );
MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( TextureCube ) cubes;

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    uint2 pixel = uint2( position.xy );
    uint mip = 0;
    uint top = 0;

    while ( mip + 1 < parameters.mMips && pixel.y >= top + GetProbeAtlasCell( parameters.mSize, mip ) ) {
        top += GetProbeAtlasCell( parameters.mSize, mip );
        ++mip;
    }

    uint cell = GetProbeAtlasCell( parameters.mSize, mip );
    uint face = pixel.x / cell;
    if ( face >= kReflectionProbeFaceCount ) {
        return float4( 0, 0, 0, 1 );
    }

    uint size = max( parameters.mSize >> mip, 1u );
    uint2 texel = uint2( pixel.x - face * cell, pixel.y - top ) * size / cell;
    float3 direction = CubeFaceDirection( face, ( float2( texel ) + 0.5 ) / float( size ) );
    return float4( cubes[parameters.mSource].SampleLevel( samplers[parameters.mSampler], direction, float( mip ) ).rgb, 1 );
}
