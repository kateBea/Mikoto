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

// Low-discrepancy sampling after PBRT v4 ( Pharr, Jakob, Humphreys, 4th edition ), chapter 8.
//
// The path tracer draws every random number through a ZSobolSampler ( section 8.7.7 ): Owen-scrambled
// Sobol' points whose sample indices follow the Morton ( Z ) order of the pixels, so neighbouring
// pixels take well-distributed parts of one global sequence and errors become blue-noise-like.
// Each requested dimension randomly permutes the base-4 digits of the index ( so dimensions
// decorrelate ) and draws from the first two Sobol' dimensions, scrambled with a seed hashed from
// the dimension.
//
// Indices: the sample index of pixel p and sample i is
//
//   m = ( Morton( p ) << log2( samples per pixel ) ) | i
//
// Digits of m in base 4 ( pairs of bits, highest first ) are each permuted by one of the 24
// permutations of { 0, 1, 2, 3 }, chosen by hashing the higher digits with the dimension ( 8.7.7 ).
// With an odd log2 sample count the last digit is a single bit, flipped by a hashed bit instead.
//
// Points: the Sobol' value of index a in dimension d is the XOR of the generator matrix columns
// selected by a's set bits ( 8.7.2 ):
//
//   x = sum_i ( a_i C_d[i] )   ( XOR sum ),   then scrambled and scaled by 2^-32
//
// Dimension 0's matrix is the bit reversal ( the van der Corput sequence ); dimension 1's is the
// Pascal matrix modulo 2, written out below. Scrambling uses PBRT's FastOwenScrambler ( 8.7.4 ), a
// hash-based approximation of nested uniform ( Owen ) scrambling applied in reversed-bit order.

#pragma once

// Largest float below one: samples stay in [ 0, 1 ) ( PBRT's OneMinusEpsilon ).
static const float kOneMinusEpsilon = 0x1.fffffep-1;

// 2^-32: one unit of a 32-bit fixed-point sample in [ 0, 1 ).
static const float kUint32ToUnitFloat = 0x1p-32;

// Sample indices reach Morton( resolution ) x samples per pixel, beyond 32 bits at 1080p with
// thousands of samples, so the generator matrices have 52 columns like PBRT's SobolMatrixSize.
static const uint kSobolMatrixSize = 52;
static const uint kSobolPointBits = 32;

// Sobol' dimension 1 generator matrix ( PBRT's SobolMatrices32 for dimension 1 ): the Pascal matrix
// modulo 2. By Lucas's theorem binomial( i, j ) is odd exactly when j's bits are a subset of i's,
// so column i has bit ( 31 - j ) set for every such j < 32.
static const uint kSobolDimension1[kSobolMatrixSize] = {
    0x80000000u, 0xc0000000u, 0xa0000000u, 0xf0000000u, 0x88000000u, 0xcc000000u, 0xaa000000u, 0xff000000u,
    0x80800000u, 0xc0c00000u, 0xa0a00000u, 0xf0f00000u, 0x88880000u, 0xcccc0000u, 0xaaaa0000u, 0xffff0000u,
    0x80008000u, 0xc000c000u, 0xa000a000u, 0xf000f000u, 0x88008800u, 0xcc00cc00u, 0xaa00aa00u, 0xff00ff00u,
    0x80808080u, 0xc0c0c0c0u, 0xa0a0a0a0u, 0xf0f0f0f0u, 0x88888888u, 0xccccccccu, 0xaaaaaaaau, 0xffffffffu,
    0x80000000u, 0xc0000000u, 0xa0000000u, 0xf0000000u, 0x88000000u, 0xcc000000u, 0xaa000000u, 0xff000000u,
    0x80800000u, 0xc0c00000u, 0xa0a00000u, 0xf0f00000u, 0x88880000u, 0xcccc0000u, 0xaaaa0000u, 0xffff0000u,
    0x80008000u, 0xc000c000u, 0xa000a000u, 0xf000f000u,
};

// The 24 permutations of the four base-4 digits ( PBRT ZSobolSampler::GetSampleIndex ).
static const uint kBase4Permutations = 24;

// MixBits output bits that choose a permutation ( its top byte ).
static const uint kPermutationHashShift = 56;
static const uint4 kDigitPermutations[kBase4Permutations] = {
    uint4( 0, 1, 2, 3 ), uint4( 0, 1, 3, 2 ), uint4( 0, 2, 1, 3 ), uint4( 0, 2, 3, 1 ), uint4( 0, 3, 2, 1 ), uint4( 0, 3, 1, 2 ),
    uint4( 1, 0, 2, 3 ), uint4( 1, 0, 3, 2 ), uint4( 1, 2, 0, 3 ), uint4( 1, 2, 3, 0 ), uint4( 1, 3, 2, 0 ), uint4( 1, 3, 0, 2 ),
    uint4( 2, 1, 0, 3 ), uint4( 2, 1, 3, 0 ), uint4( 2, 0, 1, 3 ), uint4( 2, 0, 3, 1 ), uint4( 2, 3, 0, 1 ), uint4( 2, 3, 1, 0 ),
    uint4( 3, 1, 2, 0 ), uint4( 3, 1, 0, 2 ), uint4( 3, 2, 1, 0 ), uint4( 3, 2, 0, 1 ), uint4( 3, 0, 2, 1 ), uint4( 3, 0, 1, 2 ),
};

// Bits per base-4 digit, and the mask of one digit.
static const uint kBase4DigitBits = 2;
static const uint kBase4DigitMask = 3;

// PBRT's MixBits ( hashing utilities, appendix B ): a 64-bit finaliser with full avalanche.
static const uint64_t kMixMultiplier0 = 0x7fb5d329728ea185ull;
static const uint64_t kMixMultiplier1 = 0x81dadef4bc2dd44dull;
static const uint kMixShift0 = 31;
static const uint kMixShift1 = 27;
static const uint kMixShift2 = 33;

uint64_t MixBits( uint64_t value ) {
    value ^= value >> kMixShift0;
    value *= kMixMultiplier0;
    value ^= value >> kMixShift1;
    value *= kMixMultiplier1;
    value ^= value >> kMixShift2;
    return value;
}

// Hash of a dimension and a seed: PBRT hashes their bytes with MurmurHash64A; mixing the packed
// pair has the same role ( a well-distributed 64-bit value per ( dimension, seed ) ).
uint64_t HashDimension( uint dimension, uint seed ) {
    return MixBits( ( uint64_t( seed ) << kSobolPointBits ) | uint64_t( dimension ) );
}

// Alternating-bit constant that spreads a dimension over every digit position of a hash input.
static const uint kDimensionSpread = 0x55555555u;

// FastOwenScrambler ( 8.7.4 ) constants.
static const uint kOwenMultiplier0 = 0x3d20adeau;
static const uint kOwenMultiplier1 = 0x05526c56u;
static const uint kOwenMultiplier2 = 0x53a22864u;
static const uint kOwenSeedShift = 16;

uint FastOwenScramble( uint value, uint seed ) {
    value = reversebits( value );
    value ^= value * kOwenMultiplier0;
    value += seed;
    value *= ( seed >> kOwenSeedShift ) | 1u;
    value ^= value * kOwenMultiplier1;
    value ^= value * kOwenMultiplier2;
    return reversebits( value );
}

// Sobol' sample of index a in dimension 0 or 1, Owen scrambled with seed, in [ 0, 1 ). Dimension
// 0's columns are single reversed bits ( the van der Corput radical inverse ); past bit 32 they
// fall below 32-bit precision and contribute nothing.
float SobolSample( uint64_t index, uint dimension, uint seed ) {
    uint value;

    if ( dimension == 0 ) {
        value = reversebits( uint( index ) );
    }
    else {
        value = 0;

        for ( uint bit = 0; index != 0 && bit < kSobolMatrixSize; index >>= 1, ++bit ) {
            if ( ( index & 1u ) != 0 ) {
                value ^= kSobolDimension1[bit];
            }
        }
    }

    return min( float( FastOwenScramble( value, seed ) ) * kUint32ToUnitFloat, kOneMinusEpsilon );
}

// Morton ( Z-order ) code of a pixel, PBRT's EncodeMorton2: x bits at even positions, y bits at odd ones.
uint64_t EncodeMorton2( uint2 pixel ) {
    uint64_t code = 0;

    for ( uint bit = 0; bit < kSobolPointBits; ++bit ) {
        code |= uint64_t( ( pixel.x >> bit ) & 1u ) << ( 2 * bit );
        code |= uint64_t( ( pixel.y >> bit ) & 1u ) << ( 2 * bit + 1 );
    }

    return code;
}

// A hash of a 32-bit value mapped to [ 0, 1 ): one decorrelated number per value, for choices made
// once per frame rather than per sample.
float HashToUnitFloat( uint value ) {
    return min( float( uint( MixBits( uint64_t( value ) ) ) ) * kUint32ToUnitFloat, kOneMinusEpsilon );
}

// Per-pixel sampler state. Dimensions are consumed in order; a path asks for its numbers in the
// same order at every sample, so equal dimensions mean equal roles ( PBRT's sample allocation ).
struct ZSobolSampler {
    uint64_t mMortonIndex;   // Morton( pixel ) << log2SamplesPerPixel | sample
    uint mLog2SamplesPerPixel;
    uint mBase4Digits;       // base-4 digits of the largest index
    uint mDimension;
    uint mSeed;

    // The sample index for the current dimension: the Morton index with permuted digits.
    uint64_t GetSampleIndex() {
        uint64_t sampleIndex = 0;
        bool oddPower = ( mLog2SamplesPerPixel & 1u ) != 0;
        int lastDigit = oddPower ? 1 : 0;

        for ( int digit = int( mBase4Digits ) - 1; digit >= lastDigit; --digit ) {
            uint shift = kBase4DigitBits * uint( digit ) - ( oddPower ? 1u : 0u );
            uint value = uint( mMortonIndex >> shift ) & kBase4DigitMask;
            uint64_t higher = mMortonIndex >> ( shift + kBase4DigitBits );
            uint permutation = uint( MixBits( higher ^ uint64_t( kDimensionSpread * mDimension ) ) >> kPermutationHashShift ) % kBase4Permutations;
            sampleIndex |= uint64_t( kDigitPermutations[permutation][value] ) << shift;
        }

        if ( oddPower ) {
            uint bit = uint( mMortonIndex ) & 1u;
            uint flip = uint( MixBits( ( mMortonIndex >> 1 ) ^ uint64_t( kDimensionSpread * mDimension ) ) ) & 1u;
            sampleIndex |= uint64_t( bit ^ flip );
        }

        return sampleIndex;
    }

    [mutating]
    float Get1D() {
        uint64_t index = GetSampleIndex();
        ++mDimension;
        return SobolSample( index, 0, uint( HashDimension( mDimension, mSeed ) ) );
    }

    [mutating]
    float2 Get2D() {
        uint64_t index = GetSampleIndex();
        mDimension += 2;
        uint64_t hash = HashDimension( mDimension, mSeed );
        return float2( SobolSample( index, 0, uint( hash ) ), SobolSample( index, 1, uint( hash >> kSobolPointBits ) ) );
    }
};

// Starts a pixel's sample ( PBRT's ZSobolSampler constructor and StartPixelSample ).
// samplesPerPixel is rounded up to a power of two and the resolution to a power-of-two square, which
// fixes how many base-4 digits the Morton index has.
ZSobolSampler StartPixelSample( uint2 pixel, uint2 resolution, uint samplesPerPixel, uint sampleIndex, uint seed,
    uint firstDimension = 0 ) {
    uint log2Samples = firstbithigh( max( samplesPerPixel, 1u ) - 1u ) + 1u;
    log2Samples = samplesPerPixel <= 1 ? 0u : log2Samples;
    uint resolutionPower = firstbithigh( max( max( resolution.x, resolution.y ), 2u ) - 1u ) + 1u;
    uint log4Samples = ( log2Samples + 1u ) / 2u;

    ZSobolSampler sampler;
    sampler.mLog2SamplesPerPixel = log2Samples;
    sampler.mBase4Digits = resolutionPower + log4Samples;
    sampler.mMortonIndex = ( EncodeMorton2( pixel ) << log2Samples ) | uint64_t( sampleIndex );
    sampler.mDimension = firstDimension;
    sampler.mSeed = seed;
    return sampler;
}

/** HashFloat ( B.2.7 ): a uniform number in [0, 1) hashed from a ray and a distance along it. PBRT's
 *  stochastic alpha test ( 7.1.1, GeometricPrimitive::Intersect ) uses it in place of a sampler
 *  dimension, so the decision is the same for every ray that asks about the same point and a
 *  varying number of layers does not shift the path's sample dimensions. */
static const uint kHashWordShift = 32;// packs two 32-bit words into one hash input

float HashFloat( float3 origin, float3 direction, float distance ) {
    uint64_t hash = MixBits( ( uint64_t( asuint( origin.x ) ) << kHashWordShift ) ^ uint64_t( asuint( origin.y ) ) );
    hash = MixBits( hash ^ ( uint64_t( asuint( origin.z ) ) << kHashWordShift ) ^ uint64_t( asuint( direction.x ) ) );
    hash = MixBits( hash ^ ( uint64_t( asuint( direction.y ) ) << kHashWordShift ) ^ uint64_t( asuint( direction.z ) ) );
    hash = MixBits( hash ^ uint64_t( asuint( distance ) ) );
    return min( float( uint( hash ) ) * kUint32ToUnitFloat, kOneMinusEpsilon );
}

// PCG32 ( PBRT's RNG, appendix B.2 ): for work whose count of random numbers varies ( layered walks,
// reservoirs, null-collision tracking ). Seeded from fixed sampler dimensions, it keeps those loops
// from shifting the sampler's dimensions.
static const uint64_t kPcgMultiplier = 0x5851f42d4c957f2dull;
static const uint kPcgXorShift = 18;
static const uint kPcgOutputShift = 27;
static const uint kPcgRotationShift = 59;
static const uint kPcgRotationMask = 31;

struct PcgRng {
    uint64_t mState;
    uint64_t mIncrement;

    [mutating]
    uint NextUint() {
        uint64_t old = mState;
        mState = old * kPcgMultiplier + mIncrement;
        uint xorShifted = uint( ( ( old >> kPcgXorShift ) ^ old ) >> kPcgOutputShift );
        uint rotation = uint( old >> kPcgRotationShift );
        return ( xorShifted >> rotation ) | ( xorShifted << ( ( ~rotation + 1u ) & kPcgRotationMask ) );
    }

    [mutating]
    float Uniform() {
        return min( float( NextUint() ) * kUint32ToUnitFloat, kOneMinusEpsilon );
    }

    // The PathSampler-style names, so code written against a sampler can draw from it.
    [mutating]
    float Get1D() {
        return Uniform();
    }

    [mutating]
    float2 Uniform2() {
        float x = Uniform();
        return float2( x, Uniform() );
    }
};

// RNG::SetSequence( sequence, seed ).
PcgRng MakePcgRng( uint64_t sequence, uint64_t seed ) {
    PcgRng rng;
    rng.mState = 0;
    rng.mIncrement = ( sequence << 1 ) | 1ull;
    rng.NextUint();
    rng.mState += seed;
    rng.NextUint();
    return rng;
}

// PBRT VolPathIntegrator's per-segment generator: RNG( Hash( sampler.Get1D() ), Hash( sampler.Get1D() ) ).
PcgRng MakeSegmentRng( float sequence, float seed ) {
    return MakePcgRng( MixBits( uint64_t( asuint( sequence ) ) ), MixBits( uint64_t( asuint( seed ) ) ) );
}

// Bit positions that pack a direction's three float words into one 64-bit hash input.
static const uint kHashHighWordShift = 32;
static const uint kHashMiddleWordShift = 16;

// A 64-bit hash of a direction ( or point ), seeding PcgRng from geometry.
uint64_t HashDirection( float3 w ) {
    return MixBits( ( uint64_t( asuint( w.x ) ) << kHashHighWordShift ) ^ ( uint64_t( asuint( w.y ) ) << kHashMiddleWordShift ) ^ uint64_t( asuint( w.z ) ) );
}

