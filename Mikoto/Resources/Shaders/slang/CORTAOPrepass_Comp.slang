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

// CORTAO prepass: packs linear depth and a 10-bit spheremap normal into one R32_UINT per pixel
// and writes its mip chain ( upstream CORTAOPrepass.h ). Depth reaches CORTAO as 1 / d with
// depthScale = 1 and depthOffset = 0, so its linearisation 1 / ( x scale + offset ) returns d
// unchanged and sky ( x = 0 ) matches its sky test.

#include "base/Cortao_Helpers.slang"
#include "vendor/CORTAO/CORTAOPrepass.h"

struct Parameters {
    Pointer mCamera;
    uint2 mResolution;
    uint mPositions;              // G-buffer view position.
    uint mNormals;                // G-buffer world normal.
    uint mMipCount;
    uint mRandomSeed;
    uint mTargets[kCortaoMaxMips];// One R32_UINT image per packed mip.
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) cortaoSources;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<uint> ) cortaoTargets;

float CortaoLoadDepth( int2 pixelCoords ) {
    float viewZ = cortaoSources[parameters.mPositions].Load( int3( pixelCoords, 0 ) ).z;

    return viewZ < 0.0 ? 1.0 / -viewZ : 0.0;
}

float3 CortaoLoadNormal( int2 pixelCoords ) {
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    return CortaoViewNormal( cortaoSources[parameters.mNormals], pixelCoords, camera );
}

void CortaoWritePackedData( int2 pixelCoords, int mipLevel, uint data ) {
    cortaoTargets[NonUniformResourceIndex( parameters.mTargets[mipLevel] )][pixelCoords] = data;
}

[shader( "compute" )]
[numthreads( kCortaoGroupSize, kCortaoGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    CORTAOPrepassParameters cortao;
    cortao.packedResolution = parameters.mResolution.x | ( parameters.mResolution.y << 16u );
    cortao.depthScale = 1.0;
    cortao.depthOffset = 0.0;
    cortao.randomSeed = parameters.mRandomSeed;
    cortao.mipCount = parameters.mMipCount;

    CortaoPrepass( thread.xy, cortao );
}
