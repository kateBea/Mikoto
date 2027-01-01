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

// How a project's shaders reach their data on Direct3D 11 and OpenGL, which have no descriptor tables and no addresses: one
// constant buffer, a few textures, and one texture of whole numbers that holds every buffer and all parameters of a frame
// ( UserSlots.hh ). Nothing can be written, so what computes needs another API ( Graphics.SupportsCompute ).

#pragma once

#include "Base.slang"

struct CameraInfo {
    float4x4 mViewMatrix;
    float4x4 mProjection;
    float4x4 mInverseProjection;
    float4x4 mInverseViewProjection;
    float4 mViewPosition;
    float mExposure;
};

#include "CameraMath.slang"

static const uint kMktWordColumns = 1024; // UserSlots.hh

struct MktSlotCall {
    float4x4 Transform;
    float4x4 View;
    float4x4 Projection;
    float4x4 InverseProjection;
    float4x4 InverseViewProjection;
    float4 ViewPosition;
    float Time;
    float DeltaTime;
    uint FrameIndex;
    float Weight;
    uint2 ViewSize;
    uint HasDepth;
    uint Parameters; // where they begin among the words, in steps of four; so do a mesh's corners
    uint Vertices;
    uint Indices;
    float Exposure;
    uint Padding;
};

[[vk::binding( 0, 0 )]] ConstantBuffer<MktSlotCall> mktSlotCall : register( b0 );
[[vk::binding( 1, 0 )]] SamplerState mktSlotSampler : register( s1 );
[[vk::binding( 2, 0 )]] Texture2D mktSlotTexture0 : register( t2 ); // the picture
[[vk::binding( 3, 0 )]] Texture2D mktSlotTexture1 : register( t3 ); // its depth
[[vk::binding( 4, 0 )]] Texture2D mktSlotTexture2 : register( t4 ); // those of the shader
[[vk::binding( 5, 0 )]] Texture2D mktSlotTexture3 : register( t5 );
[[vk::binding( 6, 0 )]] Texture2D mktSlotTexture4 : register( t6 );
[[vk::binding( 7, 0 )]] Texture2D mktSlotTexture5 : register( t7 );
[[vk::binding( 8, 0 )]] Texture2D mktSlotTexture6 : register( t8 );
[[vk::binding( 9, 0 )]] Texture2D mktSlotTexture7 : register( t9 );
[[vk::binding( 10, 0 )]] Texture2D<uint4> mktSlotWords : register( t10 );

static const uint kMktPictureSlot = 0;
static const uint kMktDepthSlot = 1;

MktCall MktGetSlotCall() {
    MktCall call = {};
    call.mColor = kMktPictureSlot;
    call.mWeight = mktSlotCall.Weight;
    return call;
}

MktFrame MktGetSlotFrame() {
    MktFrame frame = {};
    frame.mTime = mktSlotCall.Time;
    frame.mDeltaTime = mktSlotCall.DeltaTime;
    frame.mFrameIndex = mktSlotCall.FrameIndex;
    frame.mViewSize = mktSlotCall.ViewSize;
    frame.mDepth = mktSlotCall.HasDepth != 0 ? kMktDepthSlot : kMktNoTexture;
    frame.mNormals = kMktNoTexture;
    frame.mMotion = kMktNoTexture;
    return frame;
}

static MktCall mktCall = MktGetSlotCall();
static MktFrame mktFrame = MktGetSlotFrame();

uint4 MktLoadWords( uint index ) {
    return mktSlotWords.Load( int3( index % kMktWordColumns, index / kMktWordColumns, 0 ) );
}

// The word at the end keeps a struct without members from being nothing at all.
struct MktStored<T> {
    T mValue;
    uint mEnd;
};

// A value from the words, as the processor wrote it.
T MktLoadStored<T>( uint first, uint byteOffset ) {
    uint words[sizeof( MktStored<T> ) / sizeof( uint )];
    uint at = byteOffset / sizeof( uint );
    uint4 loaded = MktLoadWords( first + at / 4 );

    [ForceUnroll]
    for ( uint index = 0; index < sizeof( T ) / sizeof( uint ); ++index ) {
        if ( index > 0 && ( at + index ) % 4 == 0 ) {
            loaded = MktLoadWords( first + ( at + index ) / 4 );
        }

        words[index] = loaded[( at + index ) % 4];
    }

    words[sizeof( T ) / sizeof( uint )] = 0;
    return bit_cast<MktStored<T>>( words ).mValue;
}

T MktLoadParameters<T>() {
    return MktLoadStored<T>( mktSlotCall.Parameters, 0 );
}

T MktLoadElement<T>( uint buffer, uint index ) {
    return MktLoadStored<T>( buffer, index * sizeof( T ) );
}

CameraInfo MktLoadCamera() {
    CameraInfo camera = {};
    camera.mViewMatrix = mktSlotCall.View;
    camera.mProjection = mktSlotCall.Projection;
    camera.mInverseProjection = mktSlotCall.InverseProjection;
    camera.mInverseViewProjection = mktSlotCall.InverseViewProjection;
    camera.mViewPosition = mktSlotCall.ViewPosition;
    camera.mExposure = mktSlotCall.Exposure;
    return camera;
}

float4x4 MktGetTransform() {
    return mktSlotCall.Transform;
}

MktMeshCorner MktLoadMeshCorner( uint vertex ) {
    return MktLoadElement<MktMeshCorner>( mktSlotCall.Vertices, MktLoadElement<uint>( mktSlotCall.Indices, vertex ) );
}

// This renderer keeps no directions.
float3 MktLoadNormal( int2 pixel ) {
    return float3( 0 );
}

uint2 MktGetTextureSize( uint index ) {
    uint2 size = uint2( 0 );

    switch ( index ) {
        case 0: mktSlotTexture0.GetDimensions( size.x, size.y ); break;
        case 1: mktSlotTexture1.GetDimensions( size.x, size.y ); break;
        case 2: mktSlotTexture2.GetDimensions( size.x, size.y ); break;
        case 3: mktSlotTexture3.GetDimensions( size.x, size.y ); break;
        case 4: mktSlotTexture4.GetDimensions( size.x, size.y ); break;
        case 5: mktSlotTexture5.GetDimensions( size.x, size.y ); break;
        case 6: mktSlotTexture6.GetDimensions( size.x, size.y ); break;
        case 7: mktSlotTexture7.GetDimensions( size.x, size.y ); break;
    }

    return size;
}

float4 MktLoadTexture( uint index, int3 pixel ) {
    switch ( index ) {
        case 0: return mktSlotTexture0.Load( pixel );
        case 1: return mktSlotTexture1.Load( pixel );
        case 2: return mktSlotTexture2.Load( pixel );
        case 3: return mktSlotTexture3.Load( pixel );
        case 4: return mktSlotTexture4.Load( pixel );
        case 5: return mktSlotTexture5.Load( pixel );
        case 6: return mktSlotTexture6.Load( pixel );
        case 7: return mktSlotTexture7.Load( pixel );
    }

    return float4( 0 );
}

// Between pixels, and the edge beyond the edge.
float4 MktSampleSlot( uint index, float2 uv, float mip ) {
    switch ( index ) {
        case 0: return mktSlotTexture0.SampleLevel( mktSlotSampler, uv, mip );
        case 1: return mktSlotTexture1.SampleLevel( mktSlotSampler, uv, mip );
        case 2: return mktSlotTexture2.SampleLevel( mktSlotSampler, uv, mip );
        case 3: return mktSlotTexture3.SampleLevel( mktSlotSampler, uv, mip );
        case 4: return mktSlotTexture4.SampleLevel( mktSlotSampler, uv, mip );
        case 5: return mktSlotTexture5.SampleLevel( mktSlotSampler, uv, mip );
        case 6: return mktSlotTexture6.SampleLevel( mktSlotSampler, uv, mip );
        case 7: return mktSlotTexture7.SampleLevel( mktSlotSampler, uv, mip );
    }

    return float4( 0 );
}

// One sampler does for all four kinds: OpenGL counts every pair of a texture and a sampler, and has room for few.
float4 MktSampleTexture( uint index, Sampling sampling, float2 uv, float mip ) {
    if ( sampling == Sampling::LinearClamp ) {
        return MktSampleSlot( index, uv, mip );
    }

    int level = int( round( mip ) );
    int2 size = max( int2( MktGetTextureSize( index ) ) >> level, 1 );

    if ( sampling == Sampling::PointClamp ) {
        return MktLoadTexture( index, int3( clamp( int2( floor( uv * size ) ), 0, size - 1 ), level ) );
    }

    uv = frac( uv );

    if ( sampling == Sampling::PointWrap ) {
        return MktLoadTexture( index, int3( min( int2( uv * size ), size - 1 ), level ) );
    }

    // Where a repeating picture meets itself, both edges mix.
    float2 corner = uv * size - 0.5;

    if ( all( corner >= 0.0 ) && all( corner <= float2( size - 1 ) ) ) {
        return MktSampleSlot( index, uv, mip );
    }

    int2 first = int2( floor( corner ) );
    float2 blend = corner - floor( corner );
    int2 low = ( first + size ) % size;
    int2 high = ( first + 1 ) % size;
    float4 top = lerp( MktLoadTexture( index, int3( low, level ) ), MktLoadTexture( index, int3( high.x, low.y, level ) ), blend.x );
    float4 bottom = lerp( MktLoadTexture( index, int3( low.x, high.y, level ) ), MktLoadTexture( index, int3( high, level ) ), blend.x );
    return lerp( top, bottom, blend.y );
}
