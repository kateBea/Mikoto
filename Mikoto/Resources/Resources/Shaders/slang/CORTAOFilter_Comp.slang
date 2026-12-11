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

// CORTAO filter pass: a sparse, depth- and normal-aware 5-tap blur of occlusion and bent normal
// ( upstream CORTAOFilterPass.h ), so temporal filtering downstream converges cleanly. The
// result is published as RGBA16F: occlusion, then the bent normal rotated back to world space.

#define CORTAO_FILTER_BENT_NORMAL 1

#include "base/Cortao_Helpers.slang"
#include "vendor/CORTAO/CORTAOFilterPass.h"

static const float kCortaoSnormScale = 127.0;

struct Parameters {
    Pointer mCamera;
    uint2 mResolution;
    uint mPacked;        // Mip 0 of the packed depth and normal.
    uint mOcclusion;     // Main pass output.
    uint mOutput;
    float mDepthSensitivity;
    float mNormalSensitivity;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

MKT_DECLARE_TEXTURE_SRV( Texture2D<uint> ) cortaoPacked;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) cortaoOutputs;

// Gather emulation: the 2 x 2 texels around uv, offset in texels, in Gather's order
// ( x = ( 0, 1 ), y = ( 1, 1 ), z = ( 1, 0 ), w = ( 0, 0 ) ); texels outside read 0.
uint4 CortaoGatherIndex( uint image, float2 texCoords, int2 offset ) {
    int2 base = int2( floor( texCoords * float2( parameters.mResolution ) - 0.5 ) ) + offset;
    int2 corners[4] = { base + int2( 0, 1 ), base + int2( 1, 1 ), base + int2( 1, 0 ), base };
    uint4 result = 0;

    for ( uint index = 0; index < 4; ++index ) {
        if ( all( corners[index] >= 0 ) && all( corners[index] < int2( parameters.mResolution ) ) ) {
            result[index] = cortaoPacked[image].Load( int3( corners[index], 0 ) );
        }
    }

    return result;
}

uint4 CortaoGatherPackedData( float2 texCoords, int2 offset ) {
    return CortaoGatherIndex( parameters.mPacked, texCoords, offset );
}

float4 CortaoUnpackSnorm4x8( uint packed ) {
    int4 bytes = int4( int( packed << 24 ) >> 24, int( packed << 16 ) >> 24, int( packed << 8 ) >> 24, int( packed ) >> 24 );

    return float4( bytes ) / kCortaoSnormScale;
}

float4x4 CortaoGatherSSAO( float2 texCoords, int2 offset ) {
    uint4 packed = CortaoGatherIndex( parameters.mOcclusion, texCoords, offset );

    return float4x4( CortaoUnpackSnorm4x8( packed.x ), CortaoUnpackSnorm4x8( packed.y ), CortaoUnpackSnorm4x8( packed.z ), CortaoUnpackSnorm4x8( packed.w ) );
}

// The view-to-world rotation is the transpose of the view matrix's rotation.
void CortaoWriteFilterOutput( int2 pixelCoords, float4 ssao ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float3 bent = ssao.yzw;
    float3 world = dot( bent, bent ) > 0.0 ? normalize( mul( transpose( ( float3x3 )camera.mViewMatrix ), bent ) ) : 0;

    cortaoOutputs[parameters.mOutput][pixelCoords] = float4( saturate( ssao.x ), world );
}

[shader( "compute" )]
[numthreads( kCortaoGroupSize, kCortaoGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    // The upstream filter skips sky pixels. Initialize this thread's disjoint
    // 2 x 2 block so uncovered pixels have neutral visibility every frame,
    // including pixels exposed by camera motion after geometry covered them.
    // https://github.com/carbonengine/CORTAO/blob/main/src/CORTAOFilterPass.h
    const uint2 block = thread.xy * 2u;
    for ( uint y = 0; y < 2; ++y ) {
        for ( uint x = 0; x < 2; ++x ) {
            const uint2 pixel = block + uint2( x, y );
            if ( all( pixel < parameters.mResolution ) && cortaoPacked[parameters.mPacked].Load( int3( pixel, 0 ) ) == 0u ) {
                cortaoOutputs[parameters.mOutput][pixel] = float4( 1, 0, 0, 0 );
            }
        }
    }

    CORTAOFilterPassParameters cortao;
    cortao.packedResolution = parameters.mResolution.x | ( parameters.mResolution.y << 16u );
    cortao.depthSensitivity = parameters.mDepthSensitivity;
    cortao.normalSensitivity = parameters.mNormalSensitivity;
    cortao._padding0 = 0;

    CortaoFilterPass( thread.xy, cortao );
}
