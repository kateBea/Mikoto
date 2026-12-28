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

// The deferred path's surface: what lighting needs to know about each pixel, once its material is
// worked out ( SurfaceModule.hh ). Everyday surfaces take 16 bytes, beside the distance and the normal
// that raster leaves anyway ( base/SurfaceGuides.slang ):
//
//   x  base color ( sRGB 8:8:8 ), metalness 8
//   y  the triangle's normal ( octahedral 11:11 ), roughness 10
//   z  specular weight 8, index of refraction 12, occlusion 8, whether the pixel has layers 1, model 3
//   w  emission ( 9:9:9, shared exponent 5 ), or where its layers lie
//
// A zero in z is a pixel without a mesh. Rare features, like a coat or an anisotropic highlight, go
// into a record of 64 bytes in a buffer that only such pixels take from.

#pragma once

#include "Memory_Helpers.slang"
#include "PbrSurfacePoint.slang"
#include "Srgb_Helpers.slang"
#include "SurfaceGuides.slang"

static const uint kSurfaceModelBits = 3;
static const uint kSurfaceLayersBit = 1u << kSurfaceModelBits;
static const float kSurfaceIorSteps = 1024.0;// between 1 and almost 5
static const float kSurfaceMostIor = 1.0 + 4095.0 / kSurfaceIorSteps;

// Layers beside the metal and the glossy diffuse, and everything the 16 bytes have no room for.
struct PackedSurfaceLayers {
    uint4 mWords[4];
};

bool HasSurface( uint4 surface ) {
    return surface.z != 0;
}

bool HasSurfaceLayers( uint4 surface ) {
    return ( surface.z & kSurfaceLayersBit ) != 0;
}

uint GetPackedSurfaceModel( uint4 surface ) {
    return ( surface.z & ( kSurfaceLayersBit - 1 ) ) - 1;
}

/** The part of a drawn character, which its specular weight makes room for. */
uint GetPackedAnimePart( uint4 surface ) {
    return surface.z >> 24;
}

uint PackUnorm( float value, uint bits ) {
    float steps = float( ( 1u << bits ) - 1u );
    return uint( round( saturate( value ) * steps ) );
}

float UnpackUnorm( uint value, uint shift, uint bits ) {
    uint mask = ( 1u << bits ) - 1u;
    return float( ( value >> shift ) & mask ) / float( mask );
}

uint PackSurfaceColor( float3 color, float alpha ) {
    float3 encoded = EncodeSrgb( saturate( color ) );
    return PackUnorm( encoded.r, 8 ) | ( PackUnorm( encoded.g, 8 ) << 8 ) | ( PackUnorm( encoded.b, 8 ) << 16 ) | ( PackUnorm( alpha, 8 ) << 24 );
}

float3 UnpackSurfaceColor( uint value ) {
    return DecodeSrgb( float3( UnpackUnorm( value, 0, 8 ), UnpackUnorm( value, 8, 8 ), UnpackUnorm( value, 16, 8 ) ) );
}

uint PackSurfaceWeights( float4 value ) {
    return PackUnorm( value.x, 8 ) | ( PackUnorm( value.y, 8 ) << 8 ) | ( PackUnorm( value.z, 8 ) << 16 ) | ( PackUnorm( value.w, 8 ) << 24 );
}

float4 UnpackSurfaceWeights( uint value ) {
    return float4( UnpackUnorm( value, 0, 8 ), UnpackUnorm( value, 8, 8 ), UnpackUnorm( value, 16, 8 ), UnpackUnorm( value, 24, 8 ) );
}

uint PackSurfaceHalves( float2 value ) {
    return f32tof16( value.x ) | ( f32tof16( value.y ) << 16 );
}

float2 UnpackSurfaceHalves( uint value ) {
    return float2( f16tof32( value & 0xFFFFu ), f16tof32( value >> 16 ) );
}

uint PackSurfaceDirection( float3 direction, uint bits ) {
    float2 octahedron = EncodeOctahedral( direction ) * 0.5 + 0.5;
    return PackUnorm( octahedron.x, bits ) | ( PackUnorm( octahedron.y, bits ) << bits );
}

float3 UnpackSurfaceDirection( uint value, uint bits ) {
    return DecodeOctahedral( float2( UnpackUnorm( value, 0, bits ), UnpackUnorm( value, bits, bits ) ) * 2.0 - 1.0 );
}

// Three positive numbers with one exponent, as RGB9E5: value = mantissa 2^( exponent - 15 - 9 ).
// https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_shared_exponent.txt
static const int kSharedExponentBias = 15;
static const int kSharedMantissaBits = 9;
static const float kSharedExponentMost = 65408.0;

uint PackSurfaceEmission( float3 emission ) {
    float3 color = clamp( emission, 0.0, kSharedExponentMost );
    float most = max( color.r, max( color.g, color.b ) );
    if ( most <= 0.0 ) {
        return 0;
    }

    int exponent = max( -kSharedExponentBias - 1, int( floor( log2( most ) ) ) ) + 1 + kSharedExponentBias;
    float scale = exp2( float( kSharedMantissaBits + kSharedExponentBias - exponent ) );

    // Rounding may carry the largest one into the next power of two.
    if ( uint( floor( most * scale + 0.5 ) ) == ( 1u << kSharedMantissaBits ) ) {
        scale *= 0.5;
        ++exponent;
    }

    uint3 mantissa = uint3( floor( color * scale + 0.5 ) );
    return mantissa.r | ( mantissa.g << 9 ) | ( mantissa.b << 18 ) | ( uint( exponent ) << 27 );
}

float3 UnpackSurfaceEmission( uint value ) {
    float scale = exp2( float( int( value >> 27 ) - kSharedExponentBias - kSharedMantissaBits ) );
    return float3( value & 0x1FFu, ( value >> 9 ) & 0x1FFu, ( value >> 18 ) & 0x1FFu ) * scale;
}

// Whether the 16 bytes can't say what the point is like.
bool NeedsSurfaceLayers( PbrSurfacePoint point ) {
    OpenPbrPoint p = point.mOpenPbr;

    if ( point.mModel == SurfaceModelUnlit ) {
        return false;
    }

    return SurfaceStylized( point.mModel ) || point.mModel == SurfaceModelAnime || any( p.mSpecularColor != 1.0 ) || p.mSpecularWeight > 1.0 || p.mSpecularIor < 1.0 ||
        p.mSpecularIor > kSurfaceMostIor || p.mDiffuseRoughness > 0.0 || p.mBaseWeight != 1.0 || p.mCoatWeight > 0.0 || p.mFuzzWeight > 0.0 ||
        p.mThinFilmWeight > 0.0 || p.mSpecularAnisotropy > 0.0 || p.mTransmissionWeight > 0.0 || p.mSubsurfaceWeight > 0.0 || p.mIrisWeight > 0.0 || p.mThinWalled;
}

// last is w: the emission, or the layers' place with layers.
uint4 PackSurface( PbrSurfacePoint point, bool hasLayers, uint last ) {
    OpenPbrPoint p = point.mOpenPbr;
    uint weight = point.mModel == SurfaceModelAnime ? point.mAnime.mPart : PackUnorm( p.mSpecularWeight, 8 );
    uint ior = uint( round( clamp( p.mSpecularIor - 1.0, 0.0, kSurfaceMostIor - 1.0 ) * kSurfaceIorSteps ) );

    uint4 surface;
    surface.x = PackSurfaceColor( p.mBaseColor, p.mMetalness );
    surface.y = PackSurfaceDirection( point.mReceiverNormal, 11 ) | ( PackUnorm( p.mSpecularRoughness, 10 ) << 22 );
    surface.z = ( point.mModel + 1 ) | ( hasLayers ? kSurfaceLayersBit : 0 ) | ( PackUnorm( point.mOcclusion, 8 ) << 4 ) | ( ior << 12 ) |
        ( weight << 24 );
    surface.w = last;
    return surface;
}

PackedSurfaceLayers PackSurfaceLayers( PbrSurfacePoint point ) {
    OpenPbrPoint p = point.mOpenPbr;

    PackedSurfaceLayers layers;
    layers.mWords[0] = uint4( PackSurfaceColor( p.mSpecularColor, p.mDiffuseRoughness ),
        PackSurfaceHalves( float2( p.mSpecularWeight, p.mSpecularIor ) ),
        PackSurfaceColor( p.mCoatColor, p.mCoatWeight ),
        PackSurfaceWeights( float4( p.mCoatRoughness, p.mCoatAnisotropy, p.mCoatDarkening, p.mSpecularAnisotropy ) ) );
    layers.mWords[1] = uint4( PackSurfaceDirection( point.mCoatNormal, 16 ),
        PackSurfaceDirection( point.mTangent, 16 ),
        PackSurfaceHalves( float2( p.mCoatIor, p.mCoatRotation - p.mSpecularRotation ) ),
        PackSurfaceHalves( float2( p.mThinFilmThickness, p.mThinFilmIor ) ) );
    layers.mWords[2] = uint4( PackSurfaceColor( p.mFuzzColor, p.mFuzzWeight ),
        PackSurfaceWeights( float4( p.mFuzzRoughness, p.mThinFilmWeight, p.mTransmissionWeight, p.mSubsurfaceWeight ) ),
        PackSurfaceColor( p.mTransmissionColor, p.mThinWalled ? 1.0 : 0.0 ),
        PackSurfaceColor( p.mSubsurfaceColor, p.mIrisWeight ) );
    layers.mWords[3] = uint4( PackSurfaceEmission( point.mEmission ),
        PackSurfaceHalves( point.mStylized.xy ),
        PackSurfaceHalves( point.mStylized.zw ),
        asuint( p.mBaseWeight ) );
    return layers;
}

// A drawn character's in the same 64 bytes.
PackedSurfaceLayers PackAnimeLayers( PbrSurfacePoint point ) {
    AnimePoint anime = point.mAnime;

    PackedSurfaceLayers layers;
    layers.mWords[0] = uint4( PackSurfaceColor( anime.mTint, anime.mSkin ), PackSurfaceHalves( float2( anime.mEdge, anime.mSoftness ) ),
        PackSurfaceHalves( float2( anime.mHighlight, anime.mHighlightSize ) ), PackSurfaceHalves( float2( anime.mOwnLight, anime.mBrightness ) ) );
    layers.mWords[1] = uint4( PackSurfaceEmission( point.mEmission ), PackSurfaceDirection( anime.mBall, 16 ), PackSurfaceDirection( anime.mForward, 16 ),
        PackSurfaceDirection( anime.mUp, 16 ) );
    layers.mWords[2] = uint4( PackSurfaceHalves( anime.mFaceMap ), asuint( point.mOpenPbr.mBaseWeight ), 0, 0 );
    layers.mWords[3] = uint4( 0 );
    return layers;
}

void UnpackAnimeLayers( PackedSurfaceLayers layers, inout PbrSurfacePoint point ) {
    uint4 look = layers.mWords[0];
    uint4 frame = layers.mWords[1];
    float2 edge = UnpackSurfaceHalves( look.y );
    float2 highlight = UnpackSurfaceHalves( look.z );
    float2 light = UnpackSurfaceHalves( look.w );

    point.mAnime.mTint = UnpackSurfaceColor( look.x );
    point.mAnime.mSkin = UnpackUnorm( look.x, 24, 8 );
    point.mAnime.mEdge = edge.x;
    point.mAnime.mSoftness = edge.y;
    point.mAnime.mHighlight = highlight.x;
    point.mAnime.mHighlightSize = highlight.y;
    point.mAnime.mOwnLight = light.x;
    point.mAnime.mBrightness = light.y;

    point.mEmission = UnpackSurfaceEmission( frame.x );
    point.mAnime.mBall = UnpackSurfaceDirection( frame.y, 16 );
    point.mAnime.mForward = UnpackSurfaceDirection( frame.z, 16 );
    point.mAnime.mUp = UnpackSurfaceDirection( frame.w, 16 );
    point.mAnime.mFaceMap = UnpackSurfaceHalves( layers.mWords[2].x );
    point.mOpenPbr.mBaseWeight = asfloat( layers.mWords[2].y );
}

// Where layers are taken from: SurfaceModule's buffer, how many were asked for, and its room.
struct SurfaceLayerPool {
    uint64_t mLayers;
    uint64_t mCount;
    uint mCapacity;
};

// The 16 bytes of a point, its layers stored. Without room for them it goes without for a frame, until
// the buffer has grown.
uint4 StoreSurfaceLayers( PbrSurfacePoint point, SurfaceLayerPool pool ) {
    uint last = PackSurfaceEmission( point.mEmission );
    bool hasLayers = false;

    if ( NeedsSurfaceLayers( point ) ) {
        uint slot = InterlockedAddBufferUint( pool.mCount, 0, 1 );
        hasLayers = slot < pool.mCapacity;

        if ( hasLayers ) {
            StoreBufferValue<PackedSurfaceLayers>( pool.mLayers, slot * sizeof( PackedSurfaceLayers ),
                point.mModel == SurfaceModelAnime ? PackAnimeLayers( point ) : PackSurfaceLayers( point ) );
            last = slot;
        }
    }

    return PackSurface( point, hasLayers, last );
}

// A surface without layers. The unused lobes are constants, so a shader that only sees such pixels
// compiles without them.
PbrSurfacePoint UnpackSurface( uint4 surface, float3 normal ) {
    PbrSurfacePoint point = ( PbrSurfacePoint )0;
    point.mModel = GetPackedSurfaceModel( surface );
    point.mNormal = normal;
    point.mCoatNormal = normal;
    point.mTangent = float3( 1.0, 0.0, 0.0 );
    point.mReceiverNormal = UnpackSurfaceDirection( surface.y, 11 );
    point.mOcclusion = UnpackUnorm( surface.z, 4, 8 );
    point.mEmission = UnpackSurfaceEmission( surface.w );

    point.mOpenPbr.mBaseColor = UnpackSurfaceColor( surface.x );
    point.mOpenPbr.mBaseWeight = 1.0;
    point.mOpenPbr.mMetalness = UnpackUnorm( surface.x, 24, 8 );
    point.mOpenPbr.mSpecularColor = 1.0;
    point.mOpenPbr.mSpecularWeight = UnpackUnorm( surface.z, 24, 8 );
    point.mOpenPbr.mSpecularRoughness = UnpackUnorm( surface.y, 22, 10 );
    point.mOpenPbr.mSpecularIor = 1.0 + float( ( surface.z >> 12 ) & 0xFFFu ) / kSurfaceIorSteps;
    point.mOpenPbr.mCoatIor = 1.6;
    point.mOpenPbr.mThinFilmIor = 1.4;
    point.mOpenPbr.mOpacity = 1.0;
    return point;
}

void UnpackSurfaceLayers( PackedSurfaceLayers layers, inout PbrSurfacePoint point ) {
    uint4 specular = layers.mWords[0];
    uint4 frame = layers.mWords[1];
    uint4 body = layers.mWords[2];
    uint4 rest = layers.mWords[3];

    float2 specularHalves = UnpackSurfaceHalves( specular.y );
    float4 coat = UnpackSurfaceWeights( specular.w );
    float2 coatHalves = UnpackSurfaceHalves( frame.z );
    float2 film = UnpackSurfaceHalves( frame.w );
    float4 weights = UnpackSurfaceWeights( body.y );

    point.mCoatNormal = UnpackSurfaceDirection( frame.x, 16 );
    point.mTangent = UnpackSurfaceDirection( frame.y, 16 );
    point.mEmission = UnpackSurfaceEmission( rest.x );
    point.mStylized = float4( UnpackSurfaceHalves( rest.y ), UnpackSurfaceHalves( rest.z ) );

    point.mOpenPbr.mBaseWeight = asfloat( rest.w );
    point.mOpenPbr.mDiffuseRoughness = UnpackUnorm( specular.x, 24, 8 );
    point.mOpenPbr.mSpecularColor = UnpackSurfaceColor( specular.x );
    point.mOpenPbr.mSpecularWeight = specularHalves.x;
    point.mOpenPbr.mSpecularIor = specularHalves.y;
    point.mOpenPbr.mSpecularAnisotropy = coat.w;

    point.mOpenPbr.mCoatColor = UnpackSurfaceColor( specular.z );
    point.mOpenPbr.mCoatWeight = UnpackUnorm( specular.z, 24, 8 );
    point.mOpenPbr.mCoatRoughness = coat.x;
    point.mOpenPbr.mCoatAnisotropy = coat.y;
    point.mOpenPbr.mCoatDarkening = coat.z;
    point.mOpenPbr.mCoatIor = coatHalves.x;
    point.mOpenPbr.mCoatRotation = coatHalves.y;// from the specular's, which the tangent holds

    point.mOpenPbr.mThinFilmWeight = weights.y;
    point.mOpenPbr.mThinFilmThickness = film.x;
    point.mOpenPbr.mThinFilmIor = film.y;

    point.mOpenPbr.mFuzzColor = UnpackSurfaceColor( body.x );
    point.mOpenPbr.mFuzzWeight = UnpackUnorm( body.x, 24, 8 );
    point.mOpenPbr.mFuzzRoughness = weights.x;

    point.mOpenPbr.mTransmissionWeight = weights.z;
    point.mOpenPbr.mTransmissionColor = UnpackSurfaceColor( body.z );
    point.mOpenPbr.mThinWalled = ( body.z >> 24 ) != 0;
    point.mOpenPbr.mSubsurfaceWeight = weights.w;
    point.mOpenPbr.mSubsurfaceColor = UnpackSurfaceColor( body.w );
    point.mOpenPbr.mIrisWeight = UnpackUnorm( body.w, 24, 8 );
}
