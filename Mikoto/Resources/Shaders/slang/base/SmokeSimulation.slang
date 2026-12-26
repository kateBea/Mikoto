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

// Smoke as a fluid on a grid: gas that heat drives upwards and that carries density and heat along.
//
// The velocity lives on the cells' faces, each component on its own ( x at the left side of a cell, y at its
// lower and z at its back one ), so that taking the pressure's gradient away removes the divergence exactly.
// Everything runs only in bricks that hold smoke and in their neighbours; the rest stays empty and still.
//
// Stam, "Stable Fluids", SIGGRAPH 1999.
// Fedkiw, Stam and Jensen, "Visual Simulation of Smoke", SIGGRAPH 2001 ( heat, vorticity confinement ).
// Selle and others, "An Unconditionally Stable MacCormack Method", 2008.
// Bridson and Mueller-Fischer, "Fluid Simulation", SIGGRAPH 2007 course.
// https://www.cs.ubc.ca/~rbridson/fluidsimulation/fluids_notes.pdf

#pragma once

#include "Base.slang"
#include "Memory_Helpers.slang"
#include "SmokeVoxels.slang"

static const uint kMaxSmokeSources = 16;
static const uint kMaxSmokeColliders = 32;

// SmokeSimulationFrame in SmokeTypes.hh; the sources follow it, then the colliders.
struct SmokeSimulationFrame {
    uint4 mBricks;  // along each side, and all of them
    float4 mStep;   // seconds, metres a cell, cells a metre per second moves in a step, time
    float4 mForces; // heat's lift, vorticity, turbulence ( all in m/s^2 ), how fast wind takes hold ( 1/s )
    float4 mWind;   // in the box's own directions, m/s
    float4 mUp;     // in the box's own directions; w: the share of density left after a step
    float4 mHeat;   // x: the share of heat left after a step
    uint4 mCounts;  // sources, colliders, first byte of the voxels and of the bricks' maxima
};

struct SmokeSource {
    float4 mPlace;   // in cells; w: radius in cells
    float4 mVelocity;// m/s; w: density
    float4 mHeat;    // x: heat, y: speed away from its middle, z: how fast it takes hold ( 1/s ), w: how uneven it is
};

// A box with round edges, which can also be a sphere or a capsule.
struct SmokeCollider {
    float4x4 mToShape;// from cells to metres around its middle
    float4 mShape;    // half its size; w: radius of its edges
    float4 mVelocity; // m/s, in the box's own directions
};

// Arguments of the two dispatches that run over bricks: over the active ones, and over those that just fell asleep.
static const uint kSmokeActiveArguments = 0;
static const uint kSmokeAsleepArguments = 12;

// The state of a simulation's bricks: whether each is active, then how dense each gets. Their lists are a buffer of
// their own: first the active ones, then those that fell asleep.
uint GetSmokeAsleepList( uint bricks ) {
    return bricks * sizeof( uint );
}

uint GetSmokeStateMaxima( uint bricks ) {
    return bricks * sizeof( uint );
}

struct SmokeParameters {
    uint64_t mFrame;
    uint64_t mArguments;
    uint64_t mLists;
    uint64_t mState;
    uint64_t mVoxels;
    uint mSampler;
    uint mVelocity;     // what a pass reads
    uint mSmoke;
    uint mCurl;
    uint mDivergence;
    uint mPressure;
    uint mPredicted;
    uint mOutput;       // what it writes
    uint mOutputB;
    uint mOutputC;
    uint mOutputD;
    uint mOutputE;
    uint mOutputF;
    uint mOutputG;
    uint mStage;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( SmokeParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) smokeTextures;
MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) smokeOutputs;
MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float> ) smokePressures;
MKT_DECLARE_SAMPLERS smokeSamplers;

SmokeSimulationFrame LoadSmokeFrame() {
    return LoadBufferValue<SmokeSimulationFrame>( parameters.mFrame, 0 );
}

SmokeSource LoadSmokeSource( uint index ) {
    return LoadBufferValue<SmokeSource>( parameters.mFrame, sizeof( SmokeSimulationFrame ) + index * sizeof( SmokeSource ) );
}

SmokeCollider LoadSmokeCollider( uint index ) {
    return LoadBufferValue<SmokeCollider>( parameters.mFrame, sizeof( SmokeSimulationFrame ) + kMaxSmokeSources * sizeof( SmokeSource ) + index * sizeof( SmokeCollider ) );
}

uint3 GetSmokeCells( SmokeSimulationFrame frame ) {
    return frame.mBricks.xyz * kSmokeBrickSide;
}

// The cell of a thread, for passes that run once per brick of a list.
uint3 GetListedSmokeCell( SmokeSimulationFrame frame, uint list, uint group, uint3 thread ) {
    uint index = LoadBufferValue<uint>( parameters.mLists, list + group * sizeof( uint ) );
    uint3 brick = uint3( index % frame.mBricks.x, index / frame.mBricks.x % frame.mBricks.y, index / ( frame.mBricks.x * frame.mBricks.y ) );
    return brick * kSmokeBrickSide + thread;
}

uint3 GetActiveSmokeCell( SmokeSimulationFrame frame, uint group, uint3 thread ) {
    return GetListedSmokeCell( frame, 0, group, thread );
}

// A field at a place in cells, whose middles lie on whole numbers.
float4 SampleSmokeField( SmokeSimulationFrame frame, uint texture, float3 place ) {
    return smokeTextures[texture].SampleLevel( smokeSamplers[parameters.mSampler], ( place + 0.5 ) / float3( GetSmokeCells( frame ) ), 0.0 );
}

float4 LoadSmokeField( SmokeSimulationFrame frame, uint texture, int3 cell ) {
    return smokeTextures[texture].Load( int4( clamp( cell, int3( 0 ), int3( GetSmokeCells( frame ) ) - 1 ), 0 ) );
}

// The velocity at a place: each component is sampled where it lives.
float3 GetSmokeVelocity( SmokeSimulationFrame frame, float3 place ) {
    return float3( SampleSmokeField( frame, parameters.mVelocity, place + float3( 0.5, 0.0, 0.0 ) ).x,
        SampleSmokeField( frame, parameters.mVelocity, place + float3( 0.0, 0.5, 0.0 ) ).y,
        SampleSmokeField( frame, parameters.mVelocity, place + float3( 0.0, 0.0, 0.5 ) ).z );
}

bool IsInsideSmokeBox( SmokeSimulationFrame frame, float3 place ) {
    return all( place > -0.5 ) && all( place < float3( GetSmokeCells( frame ) ) - 0.5 );
}

// Distance to a collider's surface in metres; negative inside.
float GetSmokeColliderDistance( SmokeCollider collider, float3 place ) {
    float3 q = abs( mul( collider.mToShape, float4( place, 1.0 ) ).xyz ) - collider.mShape.xyz;
    return length( max( q, 0.0 ) ) + min( max( q.x, max( q.y, q.z ) ), 0.0 ) - collider.mShape.w;
}

// Smooth noise from -1 to 1, a value on each whole number.
float GetSmokeNoise( float3 place, uint seed ) {
    int3 corner = int3( floor( place ) );
    float3 f = place - float3( corner );
    f = f * f * ( 3.0 - 2.0 * f );
    float sum = 0.0;

    for ( uint index = 0; index < 8; ++index ) {
        int3 offset = int3( index & 1u, ( index >> 1u ) & 1u, index >> 2u );
        float3 weight = select( offset == 1, f, 1.0 - f );
        // PCG in three dimensions: Jarzynski and Olano, "Hash Functions for GPU Rendering", JCGT 2020.
        uint3 v = uint3( corner + offset ) * 1664525u + 1013904223u + seed;
        v.x += v.y * v.z;
        v.y += v.z * v.x;
        v.z += v.x * v.y;
        v ^= v >> 16u;
        v.x += v.y * v.z;
        sum += ( float( v.x >> 8u ) / 8388608.0 - 1.0 ) * weight.x * weight.y * weight.z;
    }

    return sum;
}
