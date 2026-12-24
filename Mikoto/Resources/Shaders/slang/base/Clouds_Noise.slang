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

// Hashes and tiling lattice noise for the baked cloud noise textures. Every function is
// periodic in its lattice, so the textures tile without seams.
//
// Cloud noise construction: Schneider, "The Real-Time Volumetric Cloudscapes of Horizon Zero
// Dawn", SIGGRAPH 2015 Advances in Real-Time Rendering.

#pragma once

#include "ShaderConstants.slang"

// lowbias32 integer hash ( Chris Wellons, "Prospecting for Hash Functions", 2018 ).
uint CloudHash( uint value ) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;

    return value ^ ( value >> 16 );
}

// Uniform in [ 0, 1 ) from 24 bits of the hash: a float holds 24 bits exactly. The noise
// textures use the low bits and the formations the high bits, as before the rewrite, so the
// baked textures and seeded layouts are unchanged.
static const float kCloudRandomScale = 1.0 / 16777216.0;
static const uint kCloudRandomMask = 0xffffffu;
static const uint kCloudRandomShift = 8u;

float CloudRandom( uint value ) {
    return float( CloudHash( value ) & kCloudRandomMask ) * kCloudRandomScale;
}

float CloudFormationRandom( uint value ) {
    return float( CloudHash( value ) >> kCloudRandomShift ) * kCloudRandomScale;
}

// Spatial-hash primes ( Teschner et al., "Optimized Spatial Hashing for Collision Detection of
// Deformable Objects", VMV 2003 ).
static const uint3 kCloudLatticePrimes = uint3( 73856093u, 19349663u, 83492791u );

// Hash of a lattice cell wrapped into [ 0, period ): cells one period apart share a value.
uint CloudLatticeHash( int3 cell, int period ) {
    cell = ( cell % period + period ) % period;
    uint3 scrambled = uint3( cell ) * kCloudLatticePrimes;

    return CloudHash( scrambled.x ^ scrambled.y ^ scrambled.z );
}

// Seeds that decorrelate the three random components drawn from one cell.
static const uint3 kCloudGradientSeeds = uint3( 0u, 19u, 47u );
static const uint3 kCloudFeatureSeeds = uint3( 0u, 17u, 73u );

// Perlin gradient noise remapped to [ 0, 1 ] as saturate( 0.5 + 0.9 n ). Each corner contributes
// g.( p - corner ) with a hashed unit gradient, blended by the quintic fade
// f( t ) = 6 t^5 - 15 t^4 + 10 t^3 ( Perlin, "Improving Noise", SIGGRAPH 2002 ).
static const float kCloudPerlinRemapScale = 0.9;

float CloudPerlinGradientNoise( float3 p, int period ) {
    int3 cell = int3( floor( p ) );
    float3 fraction = frac( p );
    float3 fade = fraction * fraction * fraction * ( fraction * ( fraction * 6 - 15 ) + 10 );

    float value = 0;

    for ( int z = 0; z < kLinearFilterSide; ++z ) {
        for ( int y = 0; y < kLinearFilterSide; ++y ) {
            for ( int x = 0; x < kLinearFilterSide; ++x ) {
                int3 corner = int3( x, y, z );
                uint seed = CloudLatticeHash( cell + corner, period );
                float3 gradient = float3( CloudRandom( seed + kCloudGradientSeeds.x ), CloudRandom( seed + kCloudGradientSeeds.y ),
                    CloudRandom( seed + kCloudGradientSeeds.z ) ) * 2 - 1;
                gradient /= max( length( gradient ), 1e-5 );
                float3 weight = lerp( 1 - fade, fade, float3( corner ) );

                value += dot( gradient, fraction - float3( corner ) ) * weight.x * weight.y * weight.z;
            }
        }
    }

    return saturate( 0.5 + value * kCloudPerlinRemapScale );
}

// Inverted Worley F1, 1 - min | feature - p |, over one jittered feature point per cell in the
// 3x3x3 neighbourhood ( Worley, "A Cellular Texture Basis Function", SIGGRAPH 1996 ). The
// inversion turns the cellular distance into billows.
float CloudInvertedWorleyF1( float3 p, int period ) {
    int3 cell = int3( floor( p ) );
    float nearest = 3;// Larger than any distance within the neighbourhood.

    for ( int z = -1; z <= 1; ++z ) {
        for ( int y = -1; y <= 1; ++y ) {
            for ( int x = -1; x <= 1; ++x ) {
                int3 neighbour = cell + int3( x, y, z );
                uint seed = CloudLatticeHash( neighbour, period );
                float3 feature = float3( CloudRandom( seed + kCloudFeatureSeeds.x ), CloudRandom( seed + kCloudFeatureSeeds.y ),
                    CloudRandom( seed + kCloudFeatureSeeds.z ) );

                nearest = min( nearest, length( float3( neighbour ) + feature - p ) );
            }
        }
    }

    return saturate( 1 - nearest );
}

// Fractal Brownian motion: three octaves at periods P, 2P and 4P with weights 0.625, 0.25 and
// 0.125. The weights sum to 1, so the result stays in [ 0, 1 ], and every octave still tiles.
static const float3 kCloudFbmWeights = float3( 0.625, 0.25, 0.125 );

float CloudPerlinFbm( float3 uv, int period ) {
    return CloudPerlinGradientNoise( uv * period, period ) * kCloudFbmWeights.x +
           CloudPerlinGradientNoise( uv * ( period * 2 ), period * 2 ) * kCloudFbmWeights.y +
           CloudPerlinGradientNoise( uv * ( period * 4 ), period * 4 ) * kCloudFbmWeights.z;
}
