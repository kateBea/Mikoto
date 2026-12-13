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

// Strand hair records ( phase 35 ), mirroring Renderer/Hair/HairTypes.hh, and what the
// simulation, raster and traced passes share: root frames, the density grid of each groom and
// its self-shadowing march.

#pragma once

#include "Memory_Helpers.slang"

static const uint kHairGroupSize = 64;
static const uint kHairDensityResolution = 32;
static const uint kHairDensityCells = kHairDensityResolution * kHairDensityResolution * kHairDensityResolution;
static const float kHairDensityScale = 16777216.0;
static const uint kHairNoFrame = 0xffffffffu;
static const uint kHairSimulateBit = 1u << 0;
static const uint kHairResetBit = 1u << 1;

// Strands hold at most this many points ( asset::kGroomMaximumPoints ).
static const uint kHairMaximumPoints = 32;

// Body capsules a groom collides with; keep in sync with HairTypes.hh.
static const uint kHairMaxCapsules = 8;

struct HairGroomRecord {
    float4x4 mTransform;    // groom space to world, relative to the world's origin
    float4 mBoundsMinimum;  // world box of the density grid
    float4 mBoundsMaximum;
    float4 mAbsorption;     // sigma_a per unit fibre radius, w: eta
    float4 mRoughness;      // beta_m, beta_n, cuticle tilt alpha ( radians )
    float4 mSimulation;     // damping, local stiffness, global stiffness, gravity ( m/s^2 )
    float4 mCollision;      // sphere centre and radius; radius 0: none
    float4 mWind;           // wind velocity ( m/s ), w: drag ( 1/s )
    float4 mStep;           // step ( s ), step / previous step, time ( s )
    float4 mColor;          // single-pass transmittance exp( -4 sigma_a )
    uint4 mLayout;          // first strand, strand count, points per strand, first point
    uint4 mOptions;         // flags, constraint iterations, first density cell, capsule count
    float4 mCapsules[kHairMaxCapsules * 2];// capsule c: end A and radius in [ 2 c ], end B in [ 2 c + 1 ]
};

struct HairStrandRecord {
    uint mGroom;
    uint mGuide;
    uint mFrame;
    uint mPadding;
};

// The world graph's kernels ( HairWorld::RegisterWorldGraph ).
struct HairParameters {
    uint64_t mRest;
    uint64_t mPositions;
    uint64_t mPrevious;
    uint64_t mStrands;
    uint64_t mGuides;
    uint64_t mGrooms;
    uint64_t mFrames;
    uint64_t mDensity;
    uint mCount;
    uint mDispatchWidth;
    uint mMode;
    uint mPadding;
};

HairGroomRecord LoadHairGroom( uint64_t grooms, uint groom ) {
    return LoadBufferValue<HairGroomRecord>( grooms, groom * sizeof( HairGroomRecord ) );
}

HairStrandRecord LoadHairStrand( uint64_t strands, uint strand ) {
    return LoadBufferValue<HairStrandRecord>( strands, strand * sizeof( HairStrandRecord ) );
}

// Index of a thread in a dispatch folded into two dimensions ( HairWorld: dispatch ).
uint HairDispatchIndex( uint3 thread, uint width ) {
    return thread.y * width + thread.x;
}

// First point of a strand: grooms keep their strands' points contiguous.
uint HairFirstPoint( HairGroomRecord groom, uint strand ) {
    return groom.mLayout.w + ( strand - groom.mLayout.x ) * groom.mLayout.z;
}

// A strand's rest pose in the world: its skinned root frame, or its groom's transform.
float4x4 HairRootFrame( HairStrandRecord strand, HairGroomRecord groom, uint64_t frames ) {
    if ( strand.mFrame == kHairNoFrame ) {
        return groom.mTransform;
    }

    return LoadBufferValue<float4x4>( frames, strand.mFrame * sizeof( float4x4 ) );
}

// The largest axis scale of a frame: fibre radii scale with it.
float HairFrameScale( float4x4 frame ) {
    float3 x = mul( frame, float4( 1, 0, 0, 0 ) ).xyz;
    float3 y = mul( frame, float4( 0, 1, 0, 0 ) ).xyz;
    float3 z = mul( frame, float4( 0, 0, 1, 0 ) ).xyz;
    return max( length( x ), max( length( y ), length( z ) ) );
}

// =================================================
// Density grid and self-shadowing
//
// Each groom's box holds a kHairDensityResolution^3 grid of the strands' projected area A per
// cell ( fixed point, kHairDensityScale units per m^2 ). A cell of volume V then has extinction
// sigma = A / V: a fibre of diameter d and length l blocks d l of a ray's cross-section per l of
// travel through it. Light from direction l reaches p with
//
//   T = exp( -sum sigma_k ds ( 1 - f t ) )
//
// over the cells marched toward the light, where t is the fibre's single-pass transmittance
// ( the groom's colour ) and f the share scattered forward through it ( the TT lobe ), so
// blond hair lets more, warmer light through than black hair. A voxel form of deep opacity
// maps ( Yuksel and Keyser 2008 ).
// =================================================

static const uint kHairShadowSteps = 12;
static const float kHairForwardScatter = 0.6;
static const float kHairUnbounded = 1e30;

uint HairDensityCell( HairGroomRecord groom, float3 position ) {
    float3 extent = max( groom.mBoundsMaximum.xyz - groom.mBoundsMinimum.xyz, 1e-6 );
    int3 cell = clamp( int3( floor( ( position - groom.mBoundsMinimum.xyz ) / extent * float( kHairDensityResolution ) ) ),
        int3( 0 ), int3( int( kHairDensityResolution ) - 1 ) );
    return groom.mOptions.z + ( uint( cell.z ) * kHairDensityResolution + uint( cell.y ) ) * kHairDensityResolution + uint( cell.x );
}

// The part of the ray p + t d, 0 <= t <= maximum, inside the groom's box ( slab test ):
// x = entry, y = exit; empty when x >= y.
float2 HairBoxSpan( HairGroomRecord groom, float3 position, float3 direction, float maximum ) {
    float3 inverse = 1.0 / select( abs( direction ) > 1e-6, direction, float3( 1e-6 ) );
    float3 a = ( groom.mBoundsMinimum.xyz - position ) * inverse;
    float3 b = ( groom.mBoundsMaximum.xyz - position ) * inverse;
    float3 near = min( a, b );
    float3 far = max( a, b );
    return float2( max( max( near.x, max( near.y, near.z ) ), 0.0 ), min( min( far.x, min( far.y, far.z ) ), maximum ) );
}

// Transmittance of one groom's strands along p + t d up to maximum, marched in
// kHairShadowSteps steps over the part inside its box.
float3 HairGroomTransmittance( uint64_t density, HairGroomRecord groom, float3 position, float3 direction, float maximum ) {
    float2 span = HairBoxSpan( groom, position, direction, maximum );

    if ( span.x >= span.y ) {
        return 1.0;
    }

    float3 extent = max( groom.mBoundsMaximum.xyz - groom.mBoundsMinimum.xyz, 1e-6 );
    float3 cell = extent / float( kHairDensityResolution );
    float volume = cell.x * cell.y * cell.z;

    // Samples sit mid-step, so a receiver inside the box skips half a step: its own fibre is
    // not its shadow.
    float stepLength = ( span.y - span.x ) / float( kHairShadowSteps );
    float depth = 0.0;

    for ( uint step = 0; step < kHairShadowSteps; ++step ) {
        float3 sample = position + direction * ( span.x + ( float( step ) + 0.5 ) * stepLength );
        uint area = LoadBufferValue<uint>( density, HairDensityCell( groom, sample ) * sizeof( uint ) );
        depth += float( area ) / kHairDensityScale / volume * stepLength;
    }

    float3 blocked = 1.0 - kHairForwardScatter * groom.mColor.rgb;
    return exp( -depth * blocked );
}

// Self-shadowing of a strand point toward a light.
float3 HairShadowTransmittance( uint64_t density, HairGroomRecord groom, float3 position, float3 direction ) {
    return HairGroomTransmittance( density, groom, position, direction, kHairUnbounded );
}

// =================================================
// Hair over other surfaces
//
// Opaque surfaces under hair ( the scalp, a furred body ) take the same march through every
// groom toward each light, so hair shadows what it grows on, as it shadows itself. Ambient
// light gets one march along the surface normal: the hair above a surface hides most of the
// sky it would see ( a one-direction form of the voxel ambient occlusion UE5 grooms cast ).
// =================================================

float3 HairSurfaceTransmittance( uint64_t grooms, uint64_t density, uint count, float3 position, float3 direction, float maximum ) {
    float3 transmittance = 1.0;

    for ( uint index = 0; index < count; ++index ) {
        transmittance *= HairGroomTransmittance( density, LoadHairGroom( grooms, index ), position, direction, maximum );
    }

    return transmittance;
}
