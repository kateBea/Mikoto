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

// What raster leaves of each pixel's nearest mesh for later passes: its distance ( GBuffer_Distance )
// and its normal ( GBuffer_Normal ). The deferred path adds the ground's and far cards'. Grass, hair and
// water leave none.
//
//   distance  R32F, metres along the view axis; 0 without a mesh
//   normal    RGBA8, world space: an octahedral map in two 12-bit numbers, alpha 1 with a mesh
//   color     RGBA8, the base color; alpha 0 without a mesh, kGuideFollower where the pixel follows the exposure, and
//             from kGuideAnimeFirst up the part of a drawn character with its edge light
//   contour   RGBA8, the outline's color and its width over kContourWidthRange; for a drawn character what the picture is
//             multiplied by there ( base/AnimeShading.slang )
//
// The depth buffer isn't enough: terrain and hair are in it too, and far away its steps are coarse.
//
// Cigolle and others, "A Survey of Efficient Representations for Independent Unit Vectors", 2014.
// https://jcgt.org/published/0003/02/01/

#pragma once

#include "Camera_Helpers.slang"
#include "MaterialParameters.slang"

static const float kGuideNormalSteps = 4095.0;
static const float kGuideByte = 255.0;
static const float kGuideFollower = 0.5;

// The widest outline in pixels.
static const float kContourWidthRange = 12.0;

// Alpha in steps of a byte: part * kGuideAnimeSteps + edge light.
static const uint kGuideAnimeFirst = 193;
static const uint kGuideAnimeSteps = 10;
static const uint kGuideAnimeEnd = 253;

// Of white: what glows less isn't told from what a compressed texture leaves in its black.
static const float kFaintestGlow = 0.01;

// 1 where a component is 0 too, unlike sign().
float2 GetGuideSigns( float2 value ) {
    return select( value >= 0.0, float2( 1.0 ), float2( -1.0 ) );
}

// A direction on the octahedron, unfolded into a square from -1 to 1.
float2 EncodeOctahedral( float3 direction ) {
    float2 octahedron = direction.xy / ( abs( direction.x ) + abs( direction.y ) + abs( direction.z ) );
    return direction.z < 0.0 ? ( 1.0 - abs( octahedron.yx ) ) * GetGuideSigns( octahedron ) : octahedron;
}

float3 DecodeOctahedral( float2 octahedron ) {
    float3 direction = float3( octahedron, 1.0 - abs( octahedron.x ) - abs( octahedron.y ) );
    if ( direction.z < 0.0 ) {
        direction.xy = ( 1.0 - abs( direction.yx ) ) * GetGuideSigns( direction.xy );
    }

    return normalize( direction );
}

/** Of two numbers of 16 bits ( math::EncodeOctahedral ). */
float3 UnpackDirection( uint packed ) {
    return DecodeOctahedral( float2( packed & 0xFFFFu, packed >> 16 ) / 65535.0 * 2.0 - 1.0 );
}

float4 EncodeGuideNormal( float3 normal ) {
    float2 octahedron = EncodeOctahedral( normal );

    // 8 bits of each in red and green, the other 4 of both in blue.
    uint2 number = uint2( round( saturate( octahedron * 0.5 + 0.5 ) * kGuideNormalSteps ) );
    uint3 bytes = uint3( number >> 4u, ( ( number.x & 15u ) << 4u ) | ( number.y & 15u ) );
    return float4( float3( bytes ) / kGuideByte, 1.0 );
}

// Whether a pixel is as bright as the exposure makes white: an unlit surface, or emission that follows it.
bool FollowsExposure( CameraInfo camera, uint model, uint materialFlags, float3 emission ) {
    bool isGlowing = ( materialFlags & MaterialEmissionFollowsExposureBit ) != 0 && any( emission > kFaintestGlow * GetUnlitLight( camera ) );
    return model == SurfaceModelUnlit || isGlowing;
}

float4 EncodeGuideColor( float3 color, bool followsExposure ) {
    return float4( color, followsExposure ? kGuideFollower : 1.0 );
}

float EncodeGuideAnime( uint part, float edgeLight ) {
    return float( kGuideAnimeFirst + part * kGuideAnimeSteps + uint( round( saturate( edgeLight ) * float( kGuideAnimeSteps - 1 ) ) ) ) / kGuideByte;
}

/** Whether a pixel belongs to a drawn character; its part ( AnimePart* ) and edge light. */
bool GetGuideAnime( float4 texel, out uint part, out float edgeLight ) {
    uint code = uint( round( texel.a * kGuideByte ) );
    uint value = code - kGuideAnimeFirst;
    part = value / kGuideAnimeSteps;
    edgeLight = float( value % kGuideAnimeSteps ) / float( kGuideAnimeSteps - 1 );
    return code >= kGuideAnimeFirst && code < kGuideAnimeEnd;
}

bool IsGuideFollower( float4 texel ) {
    return abs( texel.a - kGuideFollower ) < 0.5 * kGuideFollower;
}

float3 DecodeGuideNormal( float4 texel ) {
    uint3 bytes = uint3( round( texel.rgb * kGuideByte ) );
    uint2 number = ( bytes.xy << 4u ) | uint2( bytes.z >> 4u, bytes.z & 15u );

    return DecodeOctahedral( float2( number ) / kGuideNormalSteps * 2.0 - 1.0 );
}

// View-space position of a pixel at this distance, for any projection P. With w = P₃₂ z + P₃₃:
//   x = ( w ndc.x - P₀₂ z - P₀₃ ) / P₀₀, and y likewise.
float3 GetGuidePosition( CameraInfo camera, int2 pixel, float2 size, float distance ) {
    float2 uv = ( float2( pixel ) + 0.5 ) / size;
    float2 ndc = float2( uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0 );
    float4x4 projection = camera.mProjection;

    float z = -distance;
    float w = projection[3][2] * z + projection[3][3];
    float2 shift = float2( projection[0][2], projection[1][2] ) * z + float2( projection[0][3], projection[1][3] );
    return float3( ( ndc * w - shift ) / float2( projection[0][0], projection[1][1] ), z );
}

/** View-space position, and the distance in w; all 0 where no mesh is. */
float4 LoadGuidePosition( Texture2D<float4> distances, int2 pixel, CameraInfo camera ) {
    float distance = distances.Load( int3( pixel, 0 ) ).r;
    if ( distance <= 0.0 ) {
        return float4( 0.0 );
    }

    uint width;
    uint height;
    distances.GetDimensions( width, height );
    return float4( GetGuidePosition( camera, pixel, float2( width, height ), distance ), distance );
}

float3 LoadGuideNormal( Texture2D<float4> normals, int2 pixel ) {
    return DecodeGuideNormal( normals.Load( int3( pixel, 0 ) ) );
}
