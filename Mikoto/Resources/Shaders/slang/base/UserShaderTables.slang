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

// How a project's shaders reach their data on Vulkan and Direct3D 12: by numbers into the engine's descriptor tables, and by
// addresses. UserShaderSlots.slang has the same functions for the other APIs.

#pragma once

#include "Base.slang"
#include "Camera_Helpers.slang"
#include "Memory_Helpers.slang"
#include "SurfaceGuides.slang"

MKT_DECLARE_PUSH_CONSTANT( MktCall, mktCall );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) mktTextures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) mktRWTextures;
MKT_DECLARE_STRUCTURED_SRV mktBuffers;
MKT_DECLARE_STRUCTURED_UAV mktRWBuffers;
MKT_DECLARE_SAMPLERS mktSamplers;
MKT_DECLARE_ACCEL_STRUCTURES mktScenes;

static MktFrame mktFrame = LoadBufferValue<MktFrame>( mktCall.mFrame, 0 );

T MktLoadParameters<T>() {
    return LoadBufferValue<T>( mktCall.mParameters, 0 );
}

T MktLoadElement<T>( uint buffer, uint index ) {
    return mktBuffers[NonUniformResourceIndex( buffer )].LoadByteOffset<T>( index * sizeof( T ) );
}

CameraInfo MktLoadCamera() {
    return LoadBufferValue<CameraInfo>( mktFrame.mCamera, 0 );
}

float4x4 MktGetTransform() {
    return mktCall.mTransform;
}

MktMeshCorner MktLoadMeshCorner( uint vertex ) {
    uint index = LoadBufferValue<uint>( mktCall.mIndices, vertex * sizeof( uint ) );
    return LoadBufferValue<MktMeshCorner>( mktCall.mVertices, index * sizeof( MktMeshCorner ) );
}

// Zero where nothing is drawn.
float3 MktLoadNormal( int2 pixel ) {
    float4 texel = mktTextures[mktFrame.mNormals].Load( int3( pixel, 0 ) );
    return texel.a > 0 ? DecodeGuideNormal( texel ) : float3( 0 );
}

uint MktGetSampler( Sampling sampling ) {
    switch ( sampling ) {
        case Sampling::LinearWrap: return mktFrame.mLinearWrap;
        case Sampling::PointClamp: return mktFrame.mPointClamp;
        case Sampling::PointWrap: return mktFrame.mPointWrap;
        default: return mktFrame.mLinearClamp;
    }
}

float4 MktSampleTexture( uint index, Sampling sampling, float2 uv, float mip ) {
    return mktTextures[NonUniformResourceIndex( index )].SampleLevel( mktSamplers[MktGetSampler( sampling )], uv, mip );
}

float4 MktLoadTexture( uint index, int3 pixel ) {
    return mktTextures[NonUniformResourceIndex( index )].Load( pixel );
}

uint2 MktGetTextureSize( uint index ) {
    uint2 size;
    mktTextures[NonUniformResourceIndex( index )].GetDimensions( size.x, size.y );
    return size;
}
