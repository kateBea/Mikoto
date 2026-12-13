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

// Order-independent transparency ( TransparencyModule, phase 36 ): adaptive voxel-based OIT
// ( Drobot, "Adaptive Voxel-Based Order-Independent Transparency", SIGGRAPH 2025 ).
//
// The screen is split into cells of kCellSize pixels, and depth into slices. Transparent
// surfaces add their extinction sigma = -ln( 1 - alpha ) to the voxel they fall in; a compute
// pass integrates each column from the camera, so a voxel knows the transmittance
//
//   T( s ) = exp( -sum_{k < s} sigma_k )
//
// of everything in front of it. A transparent fragment then weighs its colour by its own
// coverage times T at its depth, and the resolve lays the weighted average over the scene with
// the product of every fragment's 1 - alpha as the scene's share. No draw order is needed.
//
// Adaptive slices: an occupancy pass marks which of kTransparencyVirtualSlices thin slices
// ( logarithmic in depth ) hold any transparency; a prefix sum over them maps the occupied ones
// onto the physical slice budget ( the warp table ), so empty depth costs nothing and
// separate layers land in separate slices where the budget allows.
//
// A voxel holds the mean extinction over its cell: each fragment adds sigma / P, with P the
// pixels per cell. Summing whole sigmas would count a pane P times over its cell, so anything
// behind the first layer would get no light ( blocky cells, stair-stepped crossings ).
//
// Deviation from the talk: extinction is summed in 32-bit fixed point per voxel instead of
// four packed 8-bit lanes. Thin hair strands add alpha of a few percent, below an 8-bit step,
// so the per-pixel share needs fine steps; at 2^20 units a voxel still holds a mean extinction
// of 4096 ( transmittance exp( -4096 ) ), far past opaque, so no overflow tracking is needed
// ( the talk measures 32-bit atomics at the cost of 8-bit ones, 0.91 ms against 0.89 ms ).

#pragma once

#include "Memory_Helpers.slang"

static const uint kTransparencyVirtualSlices = 4096;
static const uint kTransparencyOccupancyWords = kTransparencyVirtualSlices / 32;

// Fixed point: units of mean extinction per voxel count ( 2^20 ).
static const float kTransparencyExtinctionScale = 1048576.0;

// Coverage is capped below 1, so -ln( 1 - alpha ) stays finite.
static const float kTransparencyMaximumAlpha = 0.999;

// Transmittance below which a slice hides everything behind it ( the early out ).
static const float kTransparencyOpaque = 1.0 / 255.0;

// A fragment is hidden once its slice lies this many slices behind the first opaque one: one
// slice of margin for the bilinear lookup.
static const uint kTransparencyHiddenMargin = 1;

// Stages of a client's draw ( push constants of meshes, particles and hair ).
static const uint kTransparencyStageShade = 0;
static const uint kTransparencyStageOccupancy = 1;
static const uint kTransparencyStageSplat = 2;

// Mirrors TransparencyFrame in Renderer/ForwardRenderer/Passes/TransparencyModule.hh.
struct TransparencyFrame {
    uint64_t mOccupancy;    // kTransparencyOccupancyWords bits, one per virtual slice
    uint64_t mWarp;         // kTransparencyVirtualSlices physical slice indices
    uint64_t mExtinction;   // channels x cells x slices fixed-point extinction
    uint64_t mTransmittance;// cells x slices RGBA8 transmittance in front of each voxel
    uint64_t mOpaque;       // per cell: the first slice whose transmittance is ~0
    uint2 mCells;           // grid size in cells
    uint mCellSize;         // pixels per cell side
    uint mSlices;           // physical slice budget
    uint mChannels;         // 1, or 3 for coloured transparency
    float mNear;            // depth range of the slices ( metres )
    float mFar;
    uint mEnabled;          // order-independent transparency in this view
};

TransparencyFrame LoadTransparencyFrame( uint64_t address ) {
    return LoadBufferValue<TransparencyFrame>( address, 0 );
}

bool TransparencyEnabled( uint64_t address ) {
    return address != 0 && LoadTransparencyFrame( address ).mEnabled != 0;
}

// Virtual slices are logarithmic in view depth z between near n and far f:
//   v = V ln( z / n ) / ln( f / n )
// so each covers the same ratio of depth, thin near the camera and wide far away.
uint TransparencyVirtualSlice( TransparencyFrame frame, float depth ) {
    float range = log( max( frame.mFar / frame.mNear, 1.0 + 1e-6 ) );
    float position = log( max( depth, frame.mNear ) / frame.mNear ) / range;
    return min( uint( saturate( position ) * float( kTransparencyVirtualSlices ) ), kTransparencyVirtualSlices - 1 );
}

uint TransparencySlice( TransparencyFrame frame, float depth ) {
    return LoadBufferValue<uint>( frame.mWarp, TransparencyVirtualSlice( frame, depth ) * sizeof( uint ) );
}

uint TransparencyCellCount( TransparencyFrame frame ) {
    return frame.mCells.x * frame.mCells.y;
}

uint TransparencyCell( TransparencyFrame frame, int2 cell ) {
    int2 clamped = clamp( cell, int2( 0 ), int2( frame.mCells ) - 1 );
    return uint( clamped.y ) * frame.mCells.x + uint( clamped.x );
}

uint TransparencyPixelCell( TransparencyFrame frame, float2 pixel ) {
    return TransparencyCell( frame, int2( pixel ) / int( frame.mCellSize ) );
}

// Occupancy stage: marks the virtual slice of a transparent fragment.
void TransparencyMarkOccupied( TransparencyFrame frame, float depth ) {
    uint slice = TransparencyVirtualSlice( frame, depth );
    InterlockedOrBufferUint( frame.mOccupancy, ( slice / 32 ) * sizeof( uint ), 1u << ( slice % 32 ) );
}

// Extinction of a surface with coverage alpha that filters light through colour c ( white for
// plain transparency ): the light it lets through is T = 1 - alpha ( 1 - c ) per channel.
float3 TransparencyExtinction( float alpha, float3 filter ) {
    float3 transmittance = 1.0 - min( alpha, kTransparencyMaximumAlpha ) * ( 1.0 - saturate( filter ) );
    return -log( max( transmittance, 1.0 - kTransparencyMaximumAlpha ) );
}

// Splat stage: adds a fragment's share of its voxel's mean extinction, sigma / P.
void TransparencySplat( TransparencyFrame frame, float2 pixel, float depth, float3 extinction ) {
    uint cell = TransparencyPixelCell( frame, pixel );
    uint slice = TransparencySlice( frame, depth );
    uint cells = TransparencyCellCount( frame );
    float share = 1.0 / float( frame.mCellSize * frame.mCellSize );
    extinction *= share;

    for ( uint channel = 0; channel < frame.mChannels; ++channel ) {
        uint voxel = ( channel * cells + cell ) * frame.mSlices + slice;
        InterlockedAddBufferUint( frame.mExtinction, voxel * sizeof( uint ), uint( extinction[channel] * kTransparencyExtinctionScale + 0.5 ) );
    }
}

float3 TransparencyVoxelTransmittance( TransparencyFrame frame, uint cell, uint slice ) {
    uint packed = LoadBufferValue<uint>( frame.mTransmittance, ( cell * frame.mSlices + slice ) * sizeof( uint ) );
    return float3( packed & 0xffu, ( packed >> 8 ) & 0xffu, ( packed >> 16 ) & 0xffu ) / 255.0;
}

// The transmittance in front of a fragment: bilinear over the four nearest cell centres, so
// cell edges do not show as steps.
float3 TransparencyTransmittance( TransparencyFrame frame, float2 pixel, float depth ) {
    uint slice = TransparencySlice( frame, depth );
    float2 position = pixel / float( frame.mCellSize ) - 0.5;
    int2 base = int2( floor( position ) );
    float2 blend = position - float2( base );

    float3 a = TransparencyVoxelTransmittance( frame, TransparencyCell( frame, base ), slice );
    float3 b = TransparencyVoxelTransmittance( frame, TransparencyCell( frame, base + int2( 1, 0 ) ), slice );
    float3 c = TransparencyVoxelTransmittance( frame, TransparencyCell( frame, base + int2( 0, 1 ) ), slice );
    float3 d = TransparencyVoxelTransmittance( frame, TransparencyCell( frame, base + int2( 1, 1 ) ), slice );
    return lerp( lerp( a, b, blend.x ), lerp( c, d, blend.x ), blend.y );
}

// Early out: true when the fragment lies behind transparency that lets nothing through.
bool TransparencyHidden( TransparencyFrame frame, float2 pixel, float depth ) {
    uint opaque = LoadBufferValue<uint>( frame.mOpaque, TransparencyPixelCell( frame, pixel ) * sizeof( uint ) );
    return TransparencySlice( frame, depth ) > opaque + kTransparencyHiddenMargin;
}

// What a shaded transparent fragment adds to the accumulation targets ( additive blending ):
//   target 0: ( w C, w ), w = alpha * T, the fragment's coverage times the light reaching it
//   target 1: sigma, its extinction per channel
// The resolve divides the first by its weight and lays it over the scene with opacity
// 1 - exp( -sum sigma ).
struct TransparencyAccumulation {
    float4 mColor;
    float4 mExtinction;
};

// The extinction target holds the filter's per-channel extinction in rgb and the plain coverage
// extinction -ln( 1 - alpha ) in a. A coloured filter lets its own colour through, so the light
// it reflects is weighted by its coverage alpha, not by 1 - T per channel ( which would remove a
// red glass's red ); the resolve takes 1 - exp( -a ) as the transparent layer's opacity.
TransparencyAccumulation TransparencyAccumulate( float3 color, float weight, float3 extinction, float alpha ) {
    TransparencyAccumulation output;
    output.mColor = float4( color * weight, weight );
    output.mExtinction = float4( extinction, -log( 1.0 - min( alpha, kTransparencyMaximumAlpha ) ) );
    return output;
}

float TransparencyWeight( TransparencyFrame frame, float2 pixel, float depth, float alpha ) {
    float3 transmittance = TransparencyTransmittance( frame, pixel, depth );
    return min( alpha, kTransparencyMaximumAlpha ) * dot( transmittance, float3( 1.0 / 3.0 ) );
}
