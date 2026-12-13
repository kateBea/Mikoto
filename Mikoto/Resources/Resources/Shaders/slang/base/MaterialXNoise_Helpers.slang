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

// MaterialX's noise library ( phase 34c ): Perlin, fractal, cell and Worley noise exactly as the
// MaterialX standard library defines them, so imported materials match other MaterialX renderers.
// Every backend runs this code: the material graph interpreter, compiled materials, the path
// tracer and the compatibility renderer.
//
// Ported from MaterialX 1.39 libraries/stdlib/genglsl/lib/mx_noise.glsl ( Apache 2.0, Contributors
// to the OpenUSD/MaterialX project ), itself a port of Open Shading Language's oslnoise.h, whose
// notice follows.
//
// ------------------------------------------------------------------------
// Copyright (c) 2009-2010 Sony Pictures Imageworks Inc., et al.
// All Rights Reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
// * Redistributions of source code must retain the above copyright
//   notice, this list of conditions and the following disclaimer.
// * Redistributions in binary form must reproduce the above copyright
//   notice, this list of conditions and the following disclaimer in the
//   documentation and/or other materials provided with the distribution.
// * Neither the name of Sony Pictures Imageworks nor the names of its
//   contributors may be used to endorse or promote products derived from
//   this software without specific prior written permission.
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
// ------------------------------------------------------------------------
//
// Hashing is Bob Jenkins' lookup3 ( final and mix rounds ) over the integer lattice coordinates.
// Perlin noise ( Perlin, "Improving Noise", SIGGRAPH 2002 ) blends gradient dot products with the
// quintic fade 6t^5 - 15t^4 + 10t^3; gradients are not normalized, so the result is scaled by
// MaterialX's measured factors ( 0.6616 in 2D, 0.9820 in 3D ). Worley noise ( Worley, "A Cellular
// Texture Basis Function", SIGGRAPH 1996 ) finds the three nearest jittered feature points in the
// 3^n surrounding cells.

#ifndef MIKOTO_MATERIALX_NOISE_HELPERS_SLANG
#define MIKOTO_MATERIALX_NOISE_HELPERS_SLANG

static const uint MxHashBase = 0xdeadbeefu;
static const float MxGradientScale2D = 0.6616;
static const float MxGradientScale3D = 0.9820;
static const float MxFarDistance = 1e6;// above any squared distance, also for jitter > 1
static const float MxCellJitterCenter = 0.5;

// lookup3's initial value for a key of @p length 32-bit words.
uint MxHashSeed( uint length ) {
    return MxHashBase + ( length << 2u ) + 13u;
}

uint MxRotate( uint x, int k ) {
    return ( x << k ) | ( x >> ( 32 - k ) );
}

void MxMix( inout uint a, inout uint b, inout uint c ) {
    a -= c; a ^= MxRotate( c, 4 ); c += b;
    b -= a; b ^= MxRotate( a, 6 ); a += c;
    c -= b; c ^= MxRotate( b, 8 ); b += a;
    a -= c; a ^= MxRotate( c, 16 ); c += b;
    b -= a; b ^= MxRotate( a, 19 ); a += c;
    c -= b; c ^= MxRotate( b, 4 ); b += a;
}

uint MxFinal( uint a, uint b, uint c ) {
    c ^= b; c -= MxRotate( b, 14 );
    a ^= c; a -= MxRotate( c, 11 );
    b ^= a; b -= MxRotate( a, 25 );
    c ^= b; c -= MxRotate( b, 16 );
    a ^= c; a -= MxRotate( c, 4 );
    b ^= a; b -= MxRotate( a, 14 );
    c ^= b; c -= MxRotate( b, 24 );
    return c;
}

uint MxHash( int x, int y ) {
    uint seed = MxHashSeed( 2u );
    return MxFinal( seed + uint( x ), seed + uint( y ), seed );
}

uint MxHash( int x, int y, int z ) {
    uint seed = MxHashSeed( 3u );
    return MxFinal( seed + uint( x ), seed + uint( y ), seed + uint( z ) );
}

// A 32-bit hash as a number in [0, 1].
float MxUnit( uint bits ) {
    return float( bits ) / float( 0xffffffffu );
}

// floor( x ) as an integer, and the fraction left.
float MxFloorFraction( float x, out int cell ) {
    cell = int( floor( x ) );
    return x - float( cell );
}

float MxFade( float t ) {
    return t * t * t * ( t * ( t * 6.0 - 15.0 ) + 10.0 );
}

// Gradient dot products: 2D picks one of ( ±1, ±2 ), ( ±2, ±1 ); 3D one of the 12 cube edges.
float MxGradient( uint hash, float x, float y ) {
    uint h = hash & 7u;
    float u = h < 4u ? x : y;
    float v = 2.0 * ( h < 4u ? y : x );
    return ( ( h & 1u ) != 0 ? -u : u ) + ( ( h & 2u ) != 0 ? -v : v );
}

float MxGradient( uint hash, float x, float y, float z ) {
    uint h = hash & 15u;
    float u = h < 8u ? x : y;
    float v = h < 4u ? y : ( ( h == 12u || h == 14u ) ? x : z );
    return ( ( h & 1u ) != 0 ? -u : u ) + ( ( h & 2u ) != 0 ? -v : v );
}

// The three channels of a vector result each take one byte of the corner's hash; the scalar
// result is the first channel ( its gradient reads the low bits of the same hash ).
float3 MxGradient3( uint hash, float x, float y ) {
    return float3( MxGradient( hash, x, y ), MxGradient( hash >> 8, x, y ), MxGradient( hash >> 16, x, y ) );
}

float3 MxGradient3( uint hash, float x, float y, float z ) {
    return float3( MxGradient( hash, x, y, z ), MxGradient( hash >> 8, x, y, z ), MxGradient( hash >> 16, x, y, z ) );
}

// Perlin noise around zero; .x is MaterialX's scalar result, .xyz its vector result.
float3 MxPerlin( float3 p, uint dimensions ) {
    int X;
    int Y;
    float fx = MxFloorFraction( p.x, X );
    float fy = MxFloorFraction( p.y, Y );
    float u = MxFade( fx );
    float v = MxFade( fy );

    if ( dimensions == 2 ) {
        float3 c00 = MxGradient3( MxHash( X, Y ), fx, fy );
        float3 c10 = MxGradient3( MxHash( X + 1, Y ), fx - 1.0, fy );
        float3 c01 = MxGradient3( MxHash( X, Y + 1 ), fx, fy - 1.0 );
        float3 c11 = MxGradient3( MxHash( X + 1, Y + 1 ), fx - 1.0, fy - 1.0 );
        return MxGradientScale2D * ( ( 1.0 - v ) * ( c00 * ( 1.0 - u ) + c10 * u ) + v * ( c01 * ( 1.0 - u ) + c11 * u ) );
    }

    int Z;
    float fz = MxFloorFraction( p.z, Z );
    float w = MxFade( fz );
    float3 c000 = MxGradient3( MxHash( X, Y, Z ), fx, fy, fz );
    float3 c100 = MxGradient3( MxHash( X + 1, Y, Z ), fx - 1.0, fy, fz );
    float3 c010 = MxGradient3( MxHash( X, Y + 1, Z ), fx, fy - 1.0, fz );
    float3 c110 = MxGradient3( MxHash( X + 1, Y + 1, Z ), fx - 1.0, fy - 1.0, fz );
    float3 c001 = MxGradient3( MxHash( X, Y, Z + 1 ), fx, fy, fz - 1.0 );
    float3 c101 = MxGradient3( MxHash( X + 1, Y, Z + 1 ), fx - 1.0, fy, fz - 1.0 );
    float3 c011 = MxGradient3( MxHash( X, Y + 1, Z + 1 ), fx, fy - 1.0, fz - 1.0 );
    float3 c111 = MxGradient3( MxHash( X + 1, Y + 1, Z + 1 ), fx - 1.0, fy - 1.0, fz - 1.0 );
    float3 near = ( 1.0 - v ) * ( c000 * ( 1.0 - u ) + c100 * u ) + v * ( c010 * ( 1.0 - u ) + c110 * u );
    float3 far = ( 1.0 - v ) * ( c001 * ( 1.0 - u ) + c101 * u ) + v * ( c011 * ( 1.0 - u ) + c111 * u );
    return MxGradientScale3D * ( ( 1.0 - w ) * near + w * far );
}

// Octaves of Perlin noise: each one lacunarity times finer and diminish times weaker.
float3 MxFractal( float3 p, uint dimensions, uint octaves, float lacunarity, float diminish ) {
    float3 result = 0.0;
    float amplitude = 1.0;

    for ( uint octave = 0; octave < octaves; ++octave ) {
        result += amplitude * MxPerlin( p, dimensions );
        amplitude *= diminish;
        p *= lacunarity;
    }

    return result;
}

// Cell noise of integer lattice coordinates: one random value per cell, or three.
float MxCellValue( int x, int y ) {
    return MxUnit( MxHash( x, y ) );
}

float MxCellValue( int x, int y, int z ) {
    return MxUnit( MxHash( x, y, z ) );
}

float3 MxCellVector( int x, int y ) {
    return float3( MxUnit( MxHash( x, y, 0 ) ), MxUnit( MxHash( x, y, 1 ) ), MxUnit( MxHash( x, y, 2 ) ) );
}

// The 3D vector keys four words ( the channel last ), mixing the first three once.
float3 MxCellVector( int x, int y, int z ) {
    uint seed = MxHashSeed( 4u );
    uint a = seed + uint( x );
    uint b = seed + uint( y );
    uint c = seed + uint( z );
    MxMix( a, b, c );
    return float3( MxUnit( MxFinal( a, b, c ) ), MxUnit( MxFinal( a + 1u, b, c ) ), MxUnit( MxFinal( a + 2u, b, c ) ) );
}

float3 MxCellNoise( float3 p, uint dimensions, bool vector ) {
    int x = int( floor( p.x ) );
    int y = int( floor( p.y ) );
    int z = int( floor( p.z ) );

    if ( dimensions == 2 ) {
        return vector ? MxCellVector( x, y ) : MxCellValue( x, y ).xxx;
    }

    return vector ? MxCellVector( x, y, z ) : MxCellValue( x, y, z ).xxx;
}

// A cell's feature point, relative to the lattice point the search started from:
// ( x, y, z ) + jittered offset, the offset hashed from the absolute cell.
float3 MxWorleyFeature( int3 offset, int3 cell, float jitter, uint dimensions ) {
    int3 absolute = offset + cell;
    float3 feature = dimensions == 2 ? float3( MxCellVector( absolute.x, absolute.y ).xy, 0.0 ) : MxCellVector( absolute.x, absolute.y, absolute.z );
    feature = ( feature - MxCellJitterCenter ) * jitter + MxCellJitterCenter;

    if ( dimensions == 2 ) {
        feature.z = 0.0;
    }

    return float3( offset ) + feature;
}

// Distances to the nearest three feature points ( Euclidean ), or with @p solid the random
// value of the nearest one's cell.
float3 MxWorley( float3 p, float jitter, uint dimensions, uint width, bool solid ) {
    int X;
    int Y;
    int Z = 0;
    float3 local;
    local.x = MxFloorFraction( p.x, X );
    local.y = MxFloorFraction( p.y, Y );
    local.z = dimensions == 2 ? 0.0 : MxFloorFraction( p.z, Z );

    if ( dimensions == 2 ) {
        Z = 0;
    }

    int3 cell = int3( X, Y, Z );

    int reachZ = dimensions == 2 ? 0 : 1;
    float3 nearest = MxFarDistance;
    float3 nearestOffset = 0.0;

    for ( int x = -1; x <= 1; ++x ) {
        for ( int y = -1; y <= 1; ++y ) {
            for ( int z = -reachZ; z <= reachZ; ++z ) {
                float3 offset = MxWorleyFeature( int3( x, y, z ), cell, jitter, dimensions ) - local;
                float distance = dot( offset, offset );

                if ( distance < nearest.x ) {
                    nearest = float3( distance, nearest.x, nearest.y );
                    nearestOffset = offset;
                }
                else if ( distance < nearest.y ) {
                    nearest = float3( nearest.x, distance, nearest.y );
                }
                else if ( distance < nearest.z ) {
                    nearest.z = distance;
                }
            }
        }
    }

    if ( solid ) {
        float3 point = nearestOffset + float3( p.xy, dimensions == 2 ? 0.0 : p.z );
        return MxCellNoise( point, dimensions, width > 1 );
    }

    return sqrt( nearest );
}

#endif// MIKOTO_MATERIALX_NOISE_HELPERS_SLANG
