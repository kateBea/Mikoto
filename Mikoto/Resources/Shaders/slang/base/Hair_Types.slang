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

// Strand hair records, mirroring Graphics/Modules/Geometry/HairWorld.hh, and what the
// simulation, raster and traced passes share: root frames, the density grid of each groom and
// its self-shadowing march.

#pragma once

#include "Memory_Helpers.slang"

static const uint kHairGroupSize = 64;
static const uint kHairDensityResolution = 64;
static const uint kHairDensityCells = kHairDensityResolution * kHairDensityResolution * kHairDensityResolution;
static const float kHairDensityScale = 16777216.0;

// Each groom's block of the density buffer: its measured box ( header ), then its cells.
static const uint kHairDensityHeaderWords = 8;
static const uint kHairDensityWords = kHairDensityHeaderWords + kHairDensityCells;
static const uint kHairNoFrame = 0xffffffffu;
static const uint kHairSimulateBit = 1u << 0;
static const uint kHairResetBit = 1u << 1;

// Strands hold at most this many points ( asset::kGroomMaximumPoints ).
static const uint kHairMaximumPoints = 32;

// Body capsules a groom collides with; keep in sync with HairTypes.hh.
static const uint kHairMaxCapsules = 8;

struct HairGroomRecord {
    float4x4 mTransform;    // groom space to world, relative to the world's origin
    float4 mBoundsMinimum;  // conservative world box ( roots or rest box plus the strands' reach ), for culling
    float4 mBoundsMaximum;
    float4 mAbsorption;     // sigma_a per unit fibre radius, w: eta
    float4 mRoughness;      // beta_m, beta_n, cuticle tilt alpha ( radians )
    float4 mSimulation;     // damping, local stiffness, global stiffness, gravity ( m/s^2 )
    float4 mCollision;      // sphere centre and radius; radius 0: none
    float4 mWind;           // wind velocity ( m/s ), w: drag ( 1/s )
    float4 mStep;           // step ( s ), step / previous step, time ( s )
    float4 mColor;          // single-pass transmittance exp( -4 sigma_a )
    uint4 mLayout;          // first strand, strand count, points per strand, first point
    uint4 mOptions;         // flags, constraint iterations, first word of the density block, capsule count
    uint4 mMaterial;        // its row in the hair's materials, or kHairNoMaterial
    float4 mCapsules[kHairMaxCapsules * 2];// capsule c: end A and radius in [ 2 c ], end B in [ 2 c + 1 ]
};

struct HairStrandRecord {
    uint mGroom;
    uint mGuide;
    uint mFrame;
    float mLength;// metres, in the groom's own space
    float2 mRootUv;
    float mRandom;
    uint mPadding;
};

static const uint kHairNoMaterial = 0xffffffffu;

/** A ribbon that stands for a bundle of strands ( asset::GroomCards ). */
struct HairCardRecord {
    uint mStrand;// the one it moves and is colored like
    uint3 mPadding;
    float4 mPicture;// corner and size in the picture of all cards
};

/** What a point of a strand looks like ( HairLook_Comp ), 8 bytes. */
struct HairLook {
    float3 mColor;               // light left after one pass through the fibre, exp( -4 sigma_a )
    float mLongitudinalRoughness;// beta_m
    float mAzimuthalRoughness;   // beta_n
};

// Colors as square roots, which keeps black hair apart from blacker hair.
uint2 PackHairLook( HairLook look ) {
    float3 root = sqrt( saturate( look.mColor ) );
    uint3 color = uint3( root * float3( 2047.0, 2047.0, 1023.0 ) + 0.5 );
    uint2 roughness = uint2( saturate( float2( look.mLongitudinalRoughness, look.mAzimuthalRoughness ) ) * 65535.0 + 0.5 );
    return uint2( color.x | ( color.y << 11 ) | ( color.z << 22 ), roughness.x | ( roughness.y << 16 ) );
}

HairLook UnpackHairLook( uint2 value ) {
    HairLook look;
    float3 root = float3( value.x & 0x7FFu, ( value.x >> 11 ) & 0x7FFu, value.x >> 22 ) / float3( 2047.0, 2047.0, 1023.0 );
    look.mColor = root * root;
    look.mLongitudinalRoughness = float( value.y & 0xFFFFu ) / 65535.0;
    look.mAzimuthalRoughness = float( value.y >> 16 ) / 65535.0;
    return look;
}

HairLook GetGroomLook( HairGroomRecord groom ) {
    HairLook look;
    look.mColor = groom.mColor.rgb;
    look.mLongitudinalRoughness = groom.mRoughness.x;
    look.mAzimuthalRoughness = groom.mRoughness.y;
    return look;
}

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
// Each groom's density box, measured every frame around its strands' points ( HairDensity_Comp's
// bounds pass ), holds a kHairDensityResolution^3 grid of the strands' projected area A per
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

// The density box pads the strands' points by one cell on every side, so trilinear reads near
// the outermost strands still find empty cells beyond them: with extent e of the points over
// n cells, a margin m = e / ( n - 2 ) makes each cell ( e + 2 m ) / n = m. Flat or empty axes
// still get kHairDensityMinimumExtent.
static const float kHairDensityMinimumExtent = 0.01;
static const uint kHairSignBit = 0x80000000u;

// Floats as uints in the same order, for atomic maxima: positive values set the sign bit,
// negative ones flip every bit. Minima are the maxima of the complement.
uint HairOrderedKey( float value ) {
    uint bits = asuint( value );
    return ( bits & kHairSignBit ) != 0 ? ~bits : bits | kHairSignBit;
}

float HairOrderedValue( uint key ) {
    return asfloat( ( key & kHairSignBit ) != 0 ? key & ~kHairSignBit : ~key );
}

// The header's words: the complements of the minimum's keys ( 0-2 ), the maximum's keys ( 4-6 ).
static const uint kHairBoxMinimumWord = 0;
static const uint kHairBoxMaximumWord = 4;

// Widens a groom's measured box to hold the box from minimum to maximum.
void HairDensityIncludeBox( uint64_t density, uint block, float3 minimum, float3 maximum ) {
    for ( uint axis = 0; axis < 3; ++axis ) {
        InterlockedMaxBufferUint( density, ( block + kHairBoxMinimumWord + axis ) * sizeof( uint ), ~HairOrderedKey( minimum[axis] ) );
        InterlockedMaxBufferUint( density, ( block + kHairBoxMaximumWord + axis ) * sizeof( uint ), HairOrderedKey( maximum[axis] ) );
    }
}

struct HairDensityBox {
    float3 mMinimum;
    float3 mCell;// one cell's size
    bool mValid; // false before any strand point was measured
};

// A groom's density box from its block's header, padded by one cell.
HairDensityBox LoadHairDensityBox( uint64_t density, HairGroomRecord groom ) {
    HairDensityBox box = ( HairDensityBox )0;
    uint block = groom.mOptions.z;
    uint3 low = LoadBufferValue<uint3>( density, ( block + kHairBoxMinimumWord ) * sizeof( uint ) );
    uint3 high = LoadBufferValue<uint3>( density, ( block + kHairBoxMaximumWord ) * sizeof( uint ) );

    // Cleared words are zero: no point measured yet.
    if ( any( high == 0u ) ) {
        return box;
    }

    float3 minimum = float3( HairOrderedValue( ~low.x ), HairOrderedValue( ~low.y ), HairOrderedValue( ~low.z ) );
    float3 maximum = float3( HairOrderedValue( high.x ), HairOrderedValue( high.y ), HairOrderedValue( high.z ) );
    float3 extent = max( maximum - minimum, kHairDensityMinimumExtent );
    float3 margin = extent / float( kHairDensityResolution - 2 );

    box.mMinimum = ( minimum + maximum - extent ) * 0.5 - margin;
    box.mCell = margin;
    box.mValid = true;
    return box;
}

uint HairDensityIndex( uint block, int3 cell ) {
    return block + kHairDensityHeaderWords + ( uint( cell.z ) * kHairDensityResolution + uint( cell.y ) ) * kHairDensityResolution + uint( cell.x );
}

// The cell holding a point ( the splat ).
uint HairDensityCell( HairGroomRecord groom, HairDensityBox box, float3 position ) {
    int3 cell = clamp( int3( floor( ( position - box.mMinimum ) / box.mCell ) ), int3( 0 ), int3( int( kHairDensityResolution ) - 1 ) );
    return HairDensityIndex( groom.mOptions.z, cell );
}

// Projected area per unit volume at a point, trilinear between the eight cell centres around it,
// so lighting changes smoothly across cells instead of in steps.
float HairDensityExtinction( uint64_t density, HairGroomRecord groom, HairDensityBox box, float3 position ) {
    float3 grid = ( position - box.mMinimum ) / box.mCell - 0.5;
    float3 base = floor( grid );
    float3 f = saturate( grid - base );
    int3 last = int3( int( kHairDensityResolution ) - 1 );
    int3 low = clamp( int3( base ), int3( 0 ), last );
    int3 high = clamp( int3( base ) + 1, int3( 0 ), last );
    uint block = groom.mOptions.z;

    float area = 0.0;

    for ( uint corner = 0; corner < 8; ++corner ) {
        bool3 upper = bool3( ( corner & 1u ) != 0, ( corner & 2u ) != 0, ( corner & 4u ) != 0 );
        int3 cell = select( upper, high, low );
        float3 weights = select( upper, f, 1.0 - f );
        area += float( LoadBufferValue<uint>( density, HairDensityIndex( block, cell ) * sizeof( uint ) ) ) * weights.x * weights.y * weights.z;
    }

    return area / kHairDensityScale / ( box.mCell.x * box.mCell.y * box.mCell.z );
}

// The part of the ray p + t d, 0 <= t <= maximum, inside the density box ( slab test ):
// x = entry, y = exit; empty when x >= y.
float2 HairBoxSpan( HairDensityBox box, float3 position, float3 direction, float maximum ) {
    float3 boxMaximum = box.mMinimum + box.mCell * float( kHairDensityResolution );
    float3 inverse = 1.0 / select( abs( direction ) > 1e-6, direction, float3( 1e-6 ) );
    float3 a = ( box.mMinimum - position ) * inverse;
    float3 b = ( boxMaximum - position ) * inverse;
    float3 near = min( a, b );
    float3 far = max( a, b );
    return float2( max( max( near.x, max( near.y, near.z ) ), 0.0 ), min( min( far.x, min( far.y, far.z ) ), maximum ) );
}

// How many fibres of one groom a ray p + t d meets on average up to maximum: the density's integral, marched in
// kHairShadowSteps steps over the part inside its box.
float GetHairCrossings( uint64_t density, HairGroomRecord groom, float3 position, float3 direction, float maximum ) {
    HairDensityBox box = LoadHairDensityBox( density, groom );

    if ( !box.mValid ) {
        return 0.0;
    }

    float2 span = HairBoxSpan( box, position, direction, maximum );

    if ( span.x >= span.y ) {
        return 0.0;
    }

    // Samples sit mid-step, so a receiver inside the box skips half a step: its own fibre is
    // not its shadow.
    float stepLength = ( span.y - span.x ) / float( kHairShadowSteps );
    float depth = 0.0;

    for ( uint step = 0; step < kHairShadowSteps; ++step ) {
        float3 sample = position + direction * ( span.x + ( float( step ) + 0.5 ) * stepLength );
        depth += HairDensityExtinction( density, groom, box, sample ) * stepLength;
    }

    return depth;
}

// The light that is left of them, a part of it scattered on through the fibres.
float3 HairGroomTransmittance( uint64_t density, HairGroomRecord groom, float3 position, float3 direction, float maximum ) {
    float3 blocked = 1.0 - kHairForwardScatter * groom.mColor.rgb;
    return exp( -GetHairCrossings( density, groom, position, direction, maximum ) * blocked );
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
