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

// What a project's own shaders include: buffers and textures as parameters, the frame, the camera, and what a
// screen effect implements. A shader's parameters are the members of one struct:
//
//     struct Flock {
//         RWBuffer<Bird> birds;
//         [Range( 0, 10 )] float speed = 2;
//     };
//     MKT_SHADER_PARAMETERS( Flock, flock );
//
// Scripts set them by name, and the editor shows them with their attributes. Names that start with mkt or Mkt
// belong to the engine and can change.

#pragma once

#include "base/Base.slang"

// Attributes of parameters.

// The editor shows a slider from min to max.
[__AttributeUsage( _AttributeTargets.Var )]
struct RangeAttribute {
    float min;
    float max;
};

// The editor shows a color picker.
[__AttributeUsage( _AttributeTargets.Var )]
struct ColorAttribute {
};

#if defined( MKT_SUPPORT_OPENGL ) || defined( MKT_SUPPORT_D3D11 )
#define MKT_USER_SHADER_SLOTS
#endif

// What the engine hands every call ( UserShaderFrame and UserShaderCall in C++ ).

// Where something is in the GPU Device's memory. Without tables nothing is read through one, and phones have no
// numbers of 64 bits.
#if defined( MKT_USER_SHADER_SLOTS )
typealias MktAddress = uint2;
#else
typealias MktAddress = uint64_t;
#endif

struct MktFrame {
    MktAddress mCamera;// CameraInfo; 0 outside a view
    float mTime;
    float mDeltaTime;
    uint mFrameIndex;
    uint mDepth;// kMktNoTexture where a view has none
    uint mNormals;
    uint mMotion;
    uint2 mViewSize;
    uint mLinearWrap;
    uint mLinearClamp;
    uint mPointWrap;
    uint mPointClamp;
};

struct MktCall {
    MktAddress mParameters;
    MktAddress mFrame;
    MktAddress mVertices;
    MktAddress mIndices;
    float4x4 mTransform;
    uint mColor;
    float mWeight;
};

static const uint kMktNoTexture = 0xFFFFFFFF;

// A mesh's corner as it is stored ( UserMeshVertex ).
struct MktMeshCorner {
    float3 mPosition;
    float3 mNormal;
    float2 mUv;
};

// How a texture is read between its pixels and beyond its edges.
enum Sampling {
    LinearClamp,
    LinearWrap,
    PointClamp,
    PointWrap,
};

#if defined( MKT_USER_SHADER_SLOTS )
#include "base/UserShaderSlots.slang"
#else
#include "base/UserShaderTables.slang"
#endif

// Declares the shader's parameters: Type is a struct of yours, Name what the shader calls them.
#define MKT_SHADER_PARAMETERS( Type, Name ) \
    typealias MktShaderParameters = Type;   \
    static Type Name = MktLoadParameters<Type>()

// The frame.

float GetTime() {
    return mktFrame.mTime;
}

float GetDeltaTime() {
    return mktFrame.mDeltaTime;
}

uint GetFrameIndex() {
    return mktFrame.mFrameIndex;
}

// Pixels of the view that is being drawn; zero for a dispatch that no view belongs to.
uint2 GetViewSize() {
    return mktFrame.mViewSize;
}

// Buffers.

// A buffer the shader reads.
struct Buffer<T> {
    uint mktIndex;

    __subscript( uint index ) -> T {
        get {
            return MktLoadElement<T>( mktIndex, index );
        }
    }
};

#if !defined( MKT_USER_SHADER_SLOTS )

// A buffer the shader reads and writes. Take an element out, change it and put it back: buffer[i].x += 1 also
// writes the whole element, and loses what another thread changed in it at that moment.
struct RWBuffer<T> {
    uint mktIndex;

    __subscript( uint index ) -> T {
        get {
            return mktRWBuffers[NonUniformResourceIndex( mktIndex )].LoadByteOffset<T>( index * sizeof( T ) );
        }
        [nonmutating] set {
            mktRWBuffers[NonUniformResourceIndex( mktIndex )].StoreByteOffset<T>( index * sizeof( T ), newValue );
        }
    }
};

extension RWBuffer<uint> {
    // Adds to a number that several threads count with. Each gets the number as it was before its own addition.
    uint Add( uint index, uint value ) {
        uint before;
        mktRWBuffers[NonUniformResourceIndex( mktIndex )].InterlockedAdd( index * sizeof( uint ), value, before );
        return before;
    }

    // The smaller, or the larger, of the number and value stays.
    void Min( uint index, uint value ) {
        mktRWBuffers[NonUniformResourceIndex( mktIndex )].InterlockedMin( index * sizeof( uint ), value );
    }

    void Max( uint index, uint value ) {
        mktRWBuffers[NonUniformResourceIndex( mktIndex )].InterlockedMax( index * sizeof( uint ), value );
    }
}

#endif

// Textures.

// A texture the shader reads.
struct Texture {
    uint mktIndex;

    // Whether there is one: a parameter that nothing set reads as zero.
    bool IsSet() {
        return mktIndex != kMktNoTexture;
    }

    float4 Sample( float2 uv, Sampling sampling = Sampling::LinearClamp, float mip = 0 ) {
        return IsSet() ? MktSampleTexture( mktIndex, sampling, uv, mip ) : float4( 0 );
    }

    // One pixel; zero outside the texture.
    float4 Load( int2 pixel, int mip = 0 ) {
        return IsSet() ? MktLoadTexture( mktIndex, int3( pixel, mip ) ) : float4( 0 );
    }

    uint2 GetSize() {
        return IsSet() ? MktGetTextureSize( mktIndex ) : uint2( 0 );
    }
};

#if !defined( MKT_USER_SHADER_SLOTS )

// A texture the shader writes, and reads pixel by pixel.
struct RWTexture {
    uint mktIndex;

    __subscript( uint2 pixel ) -> float4 {
        get {
            return mktRWTextures[NonUniformResourceIndex( mktIndex )][pixel];
        }
        [nonmutating] set {
            mktRWTextures[NonUniformResourceIndex( mktIndex )][pixel] = newValue;
        }
    }

    uint2 GetSize() {
        uint2 size;
        mktRWTextures[NonUniformResourceIndex( mktIndex )].GetDimensions( size.x, size.y );
        return size;
    }
};

#endif

// The view: for draws, screen effects and the passes of a view.

CameraInfo GetCamera() {
    return MktLoadCamera();
}

float3 GetCameraPosition() {
    return GetCamera().mViewPosition.xyz;
}

// Where a point of the world is on the screen, for SV_Position.
float4 ToScreen( float3 position ) {
    return CameraClipPosition( float4( position, 1 ), GetCamera() );
}

// The directions to the right and upward in the picture, for things that face the camera.
float3 GetCameraRight() {
    return GetCamera().mViewMatrix[0].xyz;
}

float3 GetCameraUp() {
    return GetCamera().mViewMatrix[1].xyz;
}

// The depth buffer as it is stored, from 0 near the camera to 1 where nothing is drawn. uv is 0 to 1 from the top left.
float SampleRawDepth( float2 uv ) {
    return mktFrame.mDepth == kMktNoTexture ? 1 : MktSampleTexture( mktFrame.mDepth, Sampling::PointClamp, uv, 0 ).r;
}

float MktSampleDepth( float2 uv ) {
    return CameraDistanceFromDepth( GetCamera(), SampleRawDepth( uv ) );
}

float3 MktSamplePosition( float2 uv ) {
    return CameraWorldFromDepth( GetCamera(), float2( uv.x * 2 - 1, 1 - uv.y * 2 ), SampleRawDepth( uv ) );
}

// Metres in front of the camera of what is seen at uv.
float SampleDepth( float2 uv ) {
    return MktSampleDepth( uv );
}

// Where in the world what is seen at uv lies.
float3 SamplePosition( float2 uv ) {
    return MktSamplePosition( uv );
}

// The direction the surface at uv faces, in the world. Zero where nothing is drawn.
float3 SampleNormal( float2 uv ) {
    return MktSampleNormal( uv );
}

float3 MktSampleNormal( float2 uv ) {
    return mktFrame.mNormals == kMktNoTexture ? float3( 0 ) : MktLoadNormal( int2( uv * float2( mktFrame.mViewSize ) ) );
}

// How far the surface at uv moved since the last frame, in uv.
float2 SampleMotion( float2 uv ) {
    return mktFrame.mMotion == kMktNoTexture ? float2( 0 ) : MktSampleTexture( mktFrame.mMotion, Sampling::PointClamp, uv, 0 ).xy;
}

// Drawing. A vertex shader gets SV_VertexID and SV_InstanceID, and takes its corner from here.

// A corner of a triangle that covers the whole picture; draw 3 vertices.
struct FullScreenVertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

FullScreenVertex GetFullScreenVertex( uint vertex ) {
    float2 uv = float2( ( vertex << 1 ) & 2, vertex & 2 );

    FullScreenVertex result;
    result.uv = uv;
    result.position = float4( uv.x * 2 - 1, 1 - uv.y * 2, 0, 1 );
    return result;
}

// A corner of a mesh ( Graphics.DrawMesh ), already where the mesh stands in the world.
struct MeshVertex {
    float3 position;
    float3 normal;
    float2 uv;
};

MeshVertex GetMeshVertex( uint vertex ) {
    MktMeshCorner stored = MktLoadMeshCorner( vertex );

    MeshVertex result;
    result.position = mul( MktGetTransform(), float4( stored.mPosition, 1 ) ).xyz;
    // Right for turned and evenly scaled meshes.
    result.normal = normalize( mul( ( float3x3 )MktGetTransform(), stored.mNormal ) );
    result.uv = stored.mUv;
    return result;
}

#if !defined( MKT_USER_SHADER_SLOTS )

// Rays. In passes of a view, with a parameter that is set to the view's scene, where the GPU Device can trace.

struct RayHit {
    bool hit;
    float distance;
    float3 position;
};

struct RayScene {
    uint mktLow; // its place among the descriptors on Direct3D 12, on Vulkan its address in two halves
    uint mktHigh;

    bool IsSet() {
        return mktLow != kMktNoTexture;
    }

    RaytracingAccelerationStructure MktOpen() {
#if defined( MKT_SUPPORT_VULKAN )
        return RaytracingAccelerationStructure( uint64_t( mktLow ) | ( uint64_t( mktHigh ) << 32 ) );
#else
        return mktScenes[mktLow];
#endif
    }

    // What a ray meets first. Cut-out leaves count as whole.
    RayHit Trace( float3 origin, float3 direction, float maxDistance = 10000, float minDistance = 0.001 ) {
        RayHit result;
        result.hit = false;
        result.distance = maxDistance;
        result.position = origin + direction * maxDistance;

        if ( !IsSet() ) {
            return result;
        }

        RayDesc ray;
        ray.Origin = origin;
        ray.Direction = direction;
        ray.TMin = minDistance;
        ray.TMax = maxDistance;

        RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
        query.TraceRayInline( MktOpen(), RAY_FLAG_FORCE_OPAQUE, 0xFF, ray );
        query.Proceed();

        if ( query.CommittedStatus() != COMMITTED_NOTHING ) {
            result.hit = true;
            result.distance = query.CommittedRayT();
            result.position = origin + direction * result.distance;
        }

        return result;
    }

    // Whether nothing lies between two points.
    bool IsVisible( float3 from, float3 to ) {
        float3 difference = to - from;
        float distance = length( difference );
        return !Trace( from, difference / max( distance, 0.0001 ), distance * 0.999 ).hit;
    }
};

#endif

#if defined( MKT_USER_SHADER_SLOTS )

// What computes and traces rays doesn't run without descriptor tables. Files that have some of it still compile for the rest.

struct RWBuffer<T> {
    uint mktIndex;

    __subscript( uint index ) -> T {
        get { return MktLoadElement<T>( mktIndex, index ); }
        [nonmutating] set {}
    }
};

extension RWBuffer<uint> {
    uint Add( uint index, uint value ) {
        return 0;
    }

    void Min( uint index, uint value ) {}
    void Max( uint index, uint value ) {}
}

struct RWTexture {
    uint mktIndex;

    __subscript( uint2 pixel ) -> float4 {
        get { return float4( 0 ); }
        [nonmutating] set {}
    }

    uint2 GetSize() {
        return uint2( 0 );
    }
};

struct RayHit {
    bool hit;
    float distance;
    float3 position;
};

struct RayScene {
    uint mktLow;
    uint mktHigh;

    bool IsSet() {
        return false;
    }

    RayHit Trace( float3 origin, float3 direction, float maxDistance = 10000, float minDistance = 0.001 ) {
        RayHit result;
        result.hit = false;
        result.distance = maxDistance;
        result.position = origin + direction * maxDistance;
        return result;
    }

    bool IsVisible( float3 from, float3 to ) {
        return true;
    }
};

#endif

// Screen effects.

// What an effect is asked about: one pixel of the picture.
struct ScreenEffectInput {
    float2 uv;   // 0 to 1 from the top left
    float2 pixel;// the pixel's middle
    float2 size; // pixels of the picture

    // The picture so far: light before tone mapping, display colors after it.
    float4 SampleColor( float2 at, Sampling sampling = Sampling::LinearClamp ) {
        return MktSampleTexture( mktCall.mColor, sampling, at, 0 );
    }

    // The same as SampleDepth( uv ), so that everything an effect reads can come from its input.
    float SampleDepth( float2 at ) {
        return MktSampleDepth( at );
    }

    float3 SampleNormal( float2 at ) {
        return MktSampleNormal( at );
    }

    float3 SamplePosition( float2 at ) {
        return MktSamplePosition( at );
    }
};

// A struct that implements this is an effect for the whole picture. Its members are its parameters; a
// post-process material names the file and shows them.
interface IScreenEffect {
    float4 Apply( ScreenEffectInput input );
};
