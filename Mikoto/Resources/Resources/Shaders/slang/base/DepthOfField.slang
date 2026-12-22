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

// Depth of field after "A Life of a Bokeh" ( Guillaume Abadie, SIGGRAPH 2018 ), the method behind
// Unreal's cinematic depth of field: https://advances.realtimerendering.com/s2018/index.htm
//
// The circle of confusion ( CoC ) is the signed radius of a point's blur: negative in front of the
// focus plane, positive behind it. It is in full-resolution pixels where a name says so and in
// half-resolution pixels everywhere else.

#pragma once

#include "Aperture.slang"
#include "Base.slang"
#include "Memory_Helpers.slang"

static const uint kDofTileSize = 8;// half-resolution pixels; one compute group covers one tile
static const float kDofMaxHalfFloat = 65504.0;

// Below this half-resolution radius a point counts as in focus.
static const float kDofFocusRadius = 0.25;

// Full-resolution radii over which the full-resolution gather hands over to the half-resolution
// layers. The full-resolution gather reaches kDofFocusReach pixels.
static const float kDofLayerFadeStart = 1.0;
static const float kDofLayerFadeEnd = 3.0;
static const int kDofFocusReach = 4;
static const int kDofFocusSide = 2 * kDofFocusReach + 1;

static const uint kDofForeground = 0;
static const uint kDofBackground = 1;

// Mirrors DepthOfFieldFrame ( DepthOfFieldModule.cc ). In the same buffer follow what
// DepthOfFieldKernel_Comp derives from the lens: the gather kernel, two offsets per row, and the
// aperture's inverse radius toward each full-resolution neighbour.
struct DofFrame {
    float mApertureArea;// as a fraction of the enclosing disk; leads so the kernel pass can store it
    uint mWidth;
    uint mHeight;
    uint mHalfWidth;
    uint mHalfHeight;
    float mNearPlane;
    float mFarPlane;
    float mFocusDistance;// meters
    float mCoCScale;     // full-resolution CoC of a point infinitely far away
    float mMaxRadius;    // full-resolution pixels
    uint mRingCount;
    uint mSampleCount;
    float mBladeCount;
    float mBladeCurvature;
    float mBladeRotation;
    uint mSpriteCapacity;// per layer; zero draws no sprites
    uint mVisualize;
    uint mPadding0;
    uint mPadding1;
    uint mPadding2;
};

static const uint kDofKernelOffset = sizeof( DofFrame );
static const uint kDofMaxSamples = 168;// seven rings
static const uint kDofApertureAreaOffset = 0;
static const uint kDofNeighbourOffset = kDofKernelOffset + ( kDofMaxSamples / 2 ) * sizeof( float4 );
static const uint kDofNeighbourCount = uint( kDofFocusSide * kDofFocusSide );
static const uint kDofKernelGroupSize = 64;

// A highlight drawn as a disk of the aperture's shape.
struct DofSprite {
    float4 mColor; // the light taken out of the gather
    float4 mCenter;// half-resolution pixel centre, CoC
};

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) dofImages;
// Slang storage format 2 is rgba16f, matching every depth of field target. Putting the format in
// the texture type also preserves it through D3D12's ResourceArray wrapper.
typedef RWTexture2D<float4, 0, 2> DofStorageImage;
MKT_DECLARE_TEXTURE_UAV( DofStorageImage ) dofOutputs;

float4 DofLoad( uint image, int2 pixel ) {
    uint width;
    uint height;
    dofImages[image].GetDimensions( width, height );

    return dofImages[image].Load( int3( clamp( pixel, int2( 0 ), int2( width, height ) - 1 ), 0 ) );
}

float3 DofClampColor( float3 color ) {
    return clamp( color, 0.0, kDofMaxHalfFloat );
}

float DofLuminance( float3 color ) {
    return dot( max( color, 0.0 ), float3( 0.2126, 0.7152, 0.0722 ) );
}

Aperture GetAperture( DofFrame frame ) {
    return Aperture( frame.mBladeCount, frame.mBladeCurvature, frame.mBladeRotation );
}

// Full-resolution CoC of a depth-buffer value. Linearize the perspective RH_ZO depth z
// ( 0 near, 1 far ), then apply the thin-lens equation:
//
//   d   = n f / ( f - z ( f - n ) )
//   CoC = clamp( scale ( 1 - focus / d ), -max, max )
float GetFullCoC( float depth, DofFrame frame ) {
    float distance = frame.mNearPlane * frame.mFarPlane / max( frame.mFarPlane - saturate( depth ) * ( frame.mFarPlane - frame.mNearPlane ), 1e-6 );
    return clamp( frame.mCoCScale * ( 1.0 - frame.mFocusDistance / max( distance, 1e-6 ) ), -frame.mMaxRadius, frame.mMaxRadius );
}

// How much of a point with this full-resolution radius belongs to the half-resolution layers; the
// rest is resolved by the full-resolution gather.
float GetLayerWeight( float fullRadius ) {
    return smoothstep( kDofLayerFadeStart, kDofLayerFadeEnd, fullRadius );
}

// ---------------------------------------------------------------- gather kernel
//
// Ring r of R holds 6 ( r + 1 ) samples. All T = 3 R ( R + 1 ) samples stand for equal areas of the
// opening, which puts ring r at the distance ( r + 1 ) / sqrt( R ( R + 1 ) ) of its radius: evenly
// spaced rings.
//
// Offsets point from a pixel to where a blurred foreground source would have to be to reach it.
// Light in front of the focus plane crosses on its way to the sensor, so background sources sit on
// the opposite side: negate the offset for them.

uint GetRingFirstSample( uint ring ) {
    return 3 * ring * ( ring + 1 );
}

uint GetRingSampleCount( uint ring ) {
    return 6 * ( ring + 1 );
}

float GetRingSpacing( DofFrame frame ) {
    return rsqrt( float( frame.mRingCount * ( frame.mRingCount + 1 ) ) );
}

float2 LoadKernelOffset( Pointer frame, uint sample ) {
    float4 row = LoadBufferValue<float4>( frame, kDofKernelOffset + ( sample / 2 ) * sizeof( float4 ) );
    return ( sample & 1 ) == 0 ? row.xy : row.zw;
}

// One over the opening's radius toward a neighbour, oriented as the kernel's offsets are.
float LoadNeighbourInverseRadius( Pointer frame, int2 offset ) {
    uint index = uint( ( offset.y + kDofFocusReach ) * kDofFocusSide + offset.x + kDofFocusReach );
    return LoadBufferValue<float>( frame, kDofNeighbourOffset + index * sizeof( float ) );
}

// Whether a disk of sample radius coc reaches a pixel distance away, softened over one ring so the
// kernel's rings don't show as steps.
float GetIntersection( float coc, float distance, float softness ) {
    return saturate( ( coc - distance ) / softness + 0.5 );
}

// ---------------------------------------------------------------- tiles
//
// A tile holds, over every tile whose blur can reach it: x the largest foreground CoC ( most
// negative ), y the smallest, z the smallest background CoC, w the largest. A tile with any pixel
// outside a layer has zero as that layer's smallest.

// Blur this uniform needs no per-sample tests.
static const float kDofUniformVariation = 0.05;

bool IsUniformForeground( float4 tile ) {
    return tile.w <= kDofFocusRadius && tile.y < -kDofFocusRadius && tile.y - tile.x <= -tile.x * kDofUniformVariation;
}

bool IsUniformBackground( float4 tile ) {
    return tile.x >= -kDofFocusRadius && tile.z > kDofFocusRadius && tile.w - tile.z <= tile.w * kDofUniformVariation;
}

// Gather source level from the ring spacing: floor( log2( spacing ) ), up to 3. A coarse level
// averages neighbours, which is safe only where the blur is uniform; elsewhere it stays at full detail.
uint GetGatherMip( float radius, bool uniform, DofFrame frame ) {
    return uniform ? uint( clamp( floor( log2( max( radius * GetRingSpacing( frame ), 1.0 ) ) ), 0.0, 3.0 ) ) : 0;
}

float4 LoadGatherSource( uint4 mips, float2 halfPixel, uint mip ) {
    return DofLoad( mips[mip], int2( floor( ( halfPixel + 0.5 ) / float( 1u << mip ) ) ) );
}

// ---------------------------------------------------------------- reduction

// Averages four neighbours without mixing layers. The foreground wins at a silhouette, so small
// foreground features survive; within a layer the largest blur does. minimumRadius is the CoC below
// which a sample counts as in focus.
float4 ReduceByCoC( float4 samples[kBilinearTapCount], float minimumRadius ) {
    float nearest = samples[0].a;
    float farthest = samples[0].a;

    for ( uint index = 1; index < kBilinearTapCount; ++index ) {
        nearest = min( nearest, samples[index].a );
        farthest = max( farthest, samples[index].a );
    }

    float reference = nearest < -minimumRadius ? nearest : farthest;
    float3 color = 0.0;
    float total = 0.0;

    for ( uint index = 0; index < kBilinearTapCount; ++index ) {
        float weight = saturate( 1.0 - abs( samples[index].a - reference ) / max( abs( reference ), 2.0 * minimumRadius ) );
        color += samples[index].rgb * weight;
        total += weight;
    }

    return float4( color / total, reference );
}
