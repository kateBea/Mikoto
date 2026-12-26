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

// The voxels of smoke, simulated or played from a clip. Every view reads one buffer of the world: 16 bits a voxel,
// in bricks of 8 x 8 x 8 that lie one after another, then one number a brick that says how dense it gets, so that
// whoever marches through can skip empty ones.
//
//   density   8 bits, stored as its root: faint smoke needs the finer steps
//   heat      8 bits
//
// Last comes how much smoke lies between a place and the sun, and above it, for every 2 x 2 x 2 voxels: two
// halves in a word, in metres of full density ( SmokeShadow_Comp ).

#pragma once

#include "Memory_Helpers.slang"

static const uint kSmokeBrickSide = 8;
static const uint kSmokeBrickVoxels = kSmokeBrickSide * kSmokeBrickSide * kSmokeBrickSide;
static const uint kSmokeBrickBytes = kSmokeBrickVoxels * 2;
static const uint kSmokeShadowSide = kSmokeBrickSide / 2;
static const uint kSmokeShadowCells = kSmokeShadowSide * kSmokeShadowSide * kSmokeShadowSide;

/** Where a volume's voxels are. */
struct SmokeGrid {
    uint64_t mData;
    uint3 mBricks;
    uint mVoxels;// bytes from the start of the buffer
    uint mMaxima;
    uint mShadows;
};

struct SmokeSample {
    float mDensity;// 0 to 1
    float mHeat;
};

uint GetSmokeBrickIndex( uint3 bricks, uint3 brick ) {
    return brick.x + bricks.x * ( brick.y + bricks.y * brick.z );
}

// Voxels and shadow cells both lie brick by brick.
uint GetBrickedIndex( uint3 bricks, uint3 cell, uint side ) {
    uint3 local = cell % side;
    return GetSmokeBrickIndex( bricks, cell / side ) * side * side * side + local.x + side * ( local.y + side * local.z );
}

// The number of a voxel within its volume.
uint GetSmokeVoxelIndex( uint3 bricks, uint3 voxel ) {
    return GetBrickedIndex( bricks, voxel, kSmokeBrickSide );
}

uint PackSmoke( float density, float heat ) {
    return uint( round( sqrt( saturate( density ) ) * 255.0 ) ) | uint( round( saturate( heat ) * 255.0 ) ) << 8u;
}

float2 UnpackSmoke( uint packed ) {
    float root = float( packed & 255u ) / 255.0;
    return float2( root * root, float( ( packed >> 8u ) & 255u ) / 255.0 );
}

// Density and heat of a voxel; nothing outside.
float2 LoadSmokeVoxel( SmokeGrid grid, int3 voxel ) {
    if ( any( voxel < 0 ) || any( voxel >= int3( grid.mBricks * kSmokeBrickSide ) ) ) {
        return float2( 0.0 );
    }

    uint index = GetSmokeVoxelIndex( grid.mBricks, uint3( voxel ) );
    uint word = LoadBufferValue<uint>( grid.mData, grid.mVoxels + ( index >> 1u ) * sizeof( uint ) );
    return UnpackSmoke( ( index & 1u ) != 0 ? word >> 16u : word );
}

/** The smoke at a place in its box, from 0 to 1 across each side. */
SmokeSample SampleSmoke( SmokeGrid grid, float3 place ) {
    float3 position = place * float3( grid.mBricks * kSmokeBrickSide ) - 0.5;
    int3 corner = int3( floor( position ) );
    float3 f = position - float3( corner );
    float2 sum = float2( 0.0 );

    for ( uint index = 0; index < 8; ++index ) {
        int3 offset = int3( index & 1u, ( index >> 1u ) & 1u, index >> 2u );
        float3 weight = select( offset == 1, f, 1.0 - f );
        sum += LoadSmokeVoxel( grid, corner + offset ) * weight.x * weight.y * weight.z;
    }

    SmokeSample sample;
    sample.mDensity = sum.x;
    sample.mHeat = sum.y;
    return sample;
}

// The highest density anywhere in a brick, with what filtering brings in from its neighbours.
float GetSmokeBrickMaximum( SmokeGrid grid, uint3 brick ) {
    return LoadBufferValue<float>( grid.mData, grid.mMaxima + GetSmokeBrickIndex( grid.mBricks, brick ) * sizeof( float ) );
}

/** The smoke towards the sun and above a place, in metres of full density. */
float2 SampleSmokeShadow( SmokeGrid grid, float3 place ) {
    int3 last = int3( grid.mBricks * kSmokeShadowSide ) - 1;
    float3 position = place * float3( last + 1 ) - 0.5;
    int3 corner = int3( floor( position ) );
    float3 f = position - float3( corner );
    float2 sum = float2( 0.0 );

    for ( uint index = 0; index < 8; ++index ) {
        int3 offset = int3( index & 1u, ( index >> 1u ) & 1u, index >> 2u );
        float3 weight = select( offset == 1, f, 1.0 - f );
        uint3 cell = uint3( clamp( corner + offset, int3( 0 ), last ) );
        uint packed = LoadBufferValue<uint>( grid.mData, grid.mShadows + GetBrickedIndex( grid.mBricks, cell, kSmokeShadowSide ) * sizeof( uint ) );
        sum += float2( f16tof32( packed & 0xffffu ), f16tof32( packed >> 16u ) ) * weight.x * weight.y * weight.z;
    }

    return sum;
}
