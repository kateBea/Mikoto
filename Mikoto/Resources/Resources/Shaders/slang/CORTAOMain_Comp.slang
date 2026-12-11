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

// CORTAO main pass: 16 samples build circular occluders around each pixel, 16 rays are traced
// against them through the occluder lookup table, and the unblocked rays give occlusion and a
// bent normal ( upstream CORTAOMainPass.h ). Output: occlusion and the view-space bent normal
// packed as four snorm8 values, for the filter pass.

#define CORTAO_SAMPLE_COUNT 16
#define CORTAO_RAY_COUNT 16
#define CORTAO_OCCLUDER_LOOKUP_TABLE 1
#define CORTAO_BENT_NORMAL_LOOKUP_TABLE 1

#include "base/Cortao_Helpers.slang"
#include "vendor/CORTAO/CORTAOMainPass.h"

// Ref:
// https://fgiesen.wordpress.com/2009/12/13/decoding-morton-codes/

static const uint3 kCortaoOccluderTableSize = uint3( 24, 24, 16 );
static const float kCortaoSnormScale = 127.0;

struct Parameters {
    Pointer mCamera;
    Pointer mBentNormalTable;      // 65536 R8G8_SNORM entries.
    uint2 mResolution;
    uint mNormals;
    uint mOccluderTable;           // 24 x 24 x 16 R16_UINT.
    uint mOutput;
    uint mMipCount;
    uint mPacked[kCortaoMaxMips];
    CortaoSettings mSettings;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) cortaoSources;
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint> ) cortaoPacked;
MKT_DECLARE_TEXTURE_SRV( Texture3D<uint> ) cortaoTables;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<uint> ) cortaoTargets;

// Point-filtered mip choice rounds to the nearest level, then clamps to the chain.
uint CortaoSamplePackedData( float2 texCoords, float mipmap ) {
    uint level = min( uint( max( round( mipmap ), 0.0 ) ), parameters.mMipCount - 1 );
    uint2 size = max( parameters.mResolution >> level, 1u );

    int2 texel;
    if ( !CortaoTexel( texCoords, size, texel ) ) {
        return 0u;
    }

    return cortaoPacked[NonUniformResourceIndex( parameters.mPacked[level] )].Load( int3( texel, 0 ) );
}

float3 CortaoLoadNormal( int2 pixelCoords ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    return CortaoViewNormal( cortaoSources[parameters.mNormals], pixelCoords, camera );
}

// Nearest texel with clamp-to-edge.
uint CortaoSampleOccluderLookupTable( float3 texCoords ) {
    int3 texel = clamp( int3( floor( texCoords * float3( kCortaoOccluderTableSize ) ) ), 0, int3( kCortaoOccluderTableSize ) - 1 );

    return cortaoTables[parameters.mOccluderTable].Load( int4( texel, 0 ) );
}

// Two signed bytes per entry, x and y; the tangent-space normal has z = sqrt( 1 - x^2 - y^2 ).
float3 CortaoLoadBentNormalLookupTable( uint rayBits ) {
    uint word = LoadBufferValue<uint>( parameters.mBentNormalTable, ( rayBits >> 1 ) * sizeof( uint ) );
    uint pair = ( rayBits & 1u ) != 0 ? word >> 16 : word & 0xffffu;
    float2 xy = float2( int2( int( pair << 24 ) >> 24, int( pair << 16 ) >> 24 ) ) / kCortaoSnormScale;

    return float3( xy, sqrt( max( 0.0, 1.0 - dot( xy, xy ) ) ) );
}

uint CortaoPackSnorm4x8( float4 value ) {
    uint4 encoded = uint4( int4( round( clamp( value, -1.0, 1.0 ) * kCortaoSnormScale ) ) ) & 0xffu;

    return encoded.x | ( encoded.y << 8 ) | ( encoded.z << 16 ) | ( encoded.w << 24 );
}

void CortaoWriteResult( int2 pixelCoords, float occlusion, float3 bentNormal, float3x3 tangentSpaceTransform, uint rayBits ) {
    cortaoTargets[parameters.mOutput][pixelCoords] = CortaoPackSnorm4x8( float4( occlusion, bentNormal ) );
}

// PopulateMainPassParameters ( upstream CORTAOParameters.h ) on the GPU. Mikoto projections
// map upward clip-space y to the top of the image, so the flipped-y variant applies. The
// upstream reads its matrices as [ row-vector ] arrays: element [ 2 ][ 0 ] there is P[ 0 ][ 2 ] here.
CORTAOMainPassParameters CortaoMainParameters( CameraInfo camera ) {
    float4x4 projection = camera.mProjection;
    float4x4 inverse = camera.mInverseProjection;

    float projX = projection[0][0];
    float projY = projection[1][1];
    float projOffsetX = projection[0][2];
    float projOffsetY = projection[1][2];

    float invX = inverse[0][0];
    float invY = inverse[1][1];
    float invOffsetX = inverse[0][3];
    float invOffsetY = inverse[1][3];

    CORTAOMainPassParameters result;
    result.packedResolution = parameters.mResolution.x | ( parameters.mResolution.y << 16u );
    result.randomSeed = parameters.mSettings.mRandomSeed;
    result.normalBias = invX / float( parameters.mResolution.x ) * sqrt( 2.0 );

    result.unprojectParams = float4( 2.0 * invX, -2.0 * invY, -invX + invOffsetX, invY - invOffsetY );
    result.projectionParams = float4( 0.5 * projX, -0.5 * projY, -0.5 + 0.5 * projOffsetX, -0.5 - 0.5 * projOffsetY );

    float maxRadius = invY * parameters.mSettings.mMaxScreenRadius * 2.0;
    result.maxApparentCircleRadiusCoefficient = maxRadius / sqrt( maxRadius * maxRadius + 1.0 );
    result.mipBias = log2( projY * float( parameters.mResolution.y ) * 0.5 ) + parameters.mSettings.mMipBias;
    result.inverseMaxSlopeCompensation = 1.0 / parameters.mSettings.mMaxSlopeCompensation;
    result.backfaceThreshold = parameters.mSettings.mBackfaceThreshold;
    result.backfaceBoost = parameters.mSettings.mBackfaceBoost;

    return result;
}

// Workgroup threads walk a Morton curve for cache locality ( upstream reference shader ).
uint2 CortaoDeinterleave( uint index ) {
    // Compact the even bits only. Without this mask, adjacent Morton bits
    // alias: 256 lanes cover just 64 pixels and leave three quarters unwritten.
    // https://fgiesen.wordpress.com/2009/12/13/decoding-morton-codes/
    uint2 p = ( uint2( index, index ) >> uint2( 0, 1 ) ) & 0x5555u;
    p = ( p ^ ( p >> 1u ) ) & 0x3333u;
    p = ( p ^ ( p >> 2u ) ) & 0x0f0fu;
    p = ( p ^ ( p >> 4u ) ) & 0x00ffu;

    return p;
}

[shader( "compute" )]
[numthreads( kCortaoMainGroupSize, kCortaoMainGroupSize, 1 )]
void main( uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    uint2 pixel = group.xy * kCortaoMainGroupSize + CortaoDeinterleave( lane );

    if ( any( pixel >= parameters.mResolution ) ) {
        return;
    }

    // The upstream main pass returns for sky. Define its raw AO too, since
    // neighbouring filter gathers can read those pixels in the same frame.
    if ( cortaoPacked[parameters.mPacked[0]].Load( int3( pixel, 0 ) ) == 0u ) {
        cortaoTargets[parameters.mOutput][pixel] = CortaoPackSnorm4x8( float4( 1, 0, 0, 0 ) );
        return;
    }

    CortaoMainPass( pixel, CortaoMainParameters( camera ) );
}
