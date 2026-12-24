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

// The real-time mode's world-space radiance cache, after NVIDIA's SHaRC ( spatially hashed radiance
// cache ) and Bevy Solari's world cache: a hash grid of voxels ( HashGrid.slang ), each holding the
// radiance surfaces in it reflect. Sparse paths fill it ( RadianceCache_Comp, update ), each frame's
// sums are blended into the stored values ( resolve ), and the DLSS RR input's paths end in it once a
// bounce has spread wide enough to land on a whole voxel ( query, PathTracing_Integrator ).
//
// The stored value is the radiance a surface reflects, without its own emission: a path ending in
// the cache adds the hit's emission ( weighted as usual ) and then the cached reflection.
//
// SHaRC's headers are not used: they need atomics on structured-buffer elements, which Mikoto's
// D3D12 buffer references ( raw views by descriptor and offset ) cannot give, and native fp16 storage.
// https://github.com/NVIDIAGameWorks/Spatial-Hash-Radiance-Cache/blob/main/docs/Integration.md
// https://jms55.github.io/posts/2026-04-12-solari-bevy-0-19

#pragma once

#include "HashGrid.slang"

// CPU layout: RayTracingModule::RadianceCacheFrame.
struct RadianceCacheFrame {
    float4 mCamera;     // xyz the camera position the voxel levels follow
    uint64_t mKeys;      // the hash grid's keys
    uint64_t mSums;      // this frame's sums: fixed-point RGB and a sample count per slot
    uint64_t mEntries;   // RadianceCacheEntry per slot
    uint mCapacity;      // slots, a power of two
    uint mFrameIndex;
    uint mReset;         // nonzero: the resolve pass clears every slot ( new buffers, a new scene )
    uint mPadding;
};

// The blended radiance and its age: frames blended ( low 16 bits ) and frames since the last sample
// ( high 16 bits ).
struct RadianceCacheEntry {
    float3 mRadiance;
    uint mFrames;
};

// Voxel sizes: 1/16 m near the camera, doubling per level, about 1/32 of the distance.
static const float kRadianceCacheMinVoxel = 0.0625;
static const float kRadianceCacheVoxelRatio = 1.0 / 32.0;

// Samples are summed as fixed point: kRadianceCacheScale steps per shader unit, each sample
// clamped to kRadianceCacheMaxSample so 400 of them fit a 32-bit sum.
static const float kRadianceCacheScale = 1000.0;
static const float kRadianceCacheMaxSample = 1.0e4;

// Blending: a voxel averages its last kRadianceCacheMaxFrames frames ( about half a second at
// 60 Hz, SHaRC's sample uses 32 ), and is freed after kRadianceCacheStaleFrames frames unsampled.
static const uint kRadianceCacheMaxFrames = 32;
static const uint kRadianceCacheStaleFrames = 64;
static const uint kRadianceCacheFrameMask = 0xffffu;
static const uint kRadianceCacheStaleShift = 16;

RadianceCacheFrame LoadRadianceCacheFrame( uint64_t address ) {
    return LoadBufferValue<RadianceCacheFrame>( address, 0 );
}

HashGrid GetRadianceCacheGrid( RadianceCacheFrame frame ) {
    HashGrid grid;
    grid.mCamera = frame.mCamera.xyz;
    grid.mCapacity = frame.mCapacity;
    grid.mKeys = frame.mKeys;
    grid.mMinVoxel = kRadianceCacheMinVoxel;
    grid.mVoxelRatio = kRadianceCacheVoxelRatio;
    return grid;
}

// The slot of the voxel at a surface, claimed if new; kHashGridInvalid where its window is full.
uint InsertRadianceCacheSlot( RadianceCacheFrame frame, float3 position, float3 normal ) {
    HashGrid grid = GetRadianceCacheGrid( frame );
    return InsertHashGridSlot( grid, GetHashGridKey( grid, position, normal ) );
}

void AddRadianceCacheSample( RadianceCacheFrame frame, uint slot, float3 radiance ) {
    uint3 value = uint3( clamp( radiance, 0.0, kRadianceCacheMaxSample ) * kRadianceCacheScale + 0.5 );
    uint offset = slot * sizeof( uint4 );

    [unroll]
    for ( uint channel = 0; channel < 3; ++channel ) {
        if ( value[channel] != 0u ) {
            InterlockedAddBufferUint( frame.mSums, offset + channel * sizeof( uint ), value[channel] );
        }
    }

    InterlockedAddBufferUint( frame.mSums, offset + 3u * sizeof( uint ), 1u );
}

// The cached reflection at a surface, where a voxel has been resolved at least once.
bool LookupRadianceCache( RadianceCacheFrame frame, float3 position, float3 normal, out float3 radiance ) {
    radiance = 0.0;
    HashGrid grid = GetRadianceCacheGrid( frame );
    uint slot = FindHashGridSlot( grid, GetHashGridKey( grid, position, normal ) );

    if ( slot == kHashGridInvalid ) {
        return false;
    }

    RadianceCacheEntry entry = LoadRWBufferValue<RadianceCacheEntry>( frame.mEntries, slot * sizeof( RadianceCacheEntry ) );

    if ( ( entry.mFrames & kRadianceCacheFrameMask ) == 0u ) {
        return false;
    }

    radiance = entry.mRadiance;
    return true;
}

// A bounce that left its vertex with solid-angle density p covers about 1/p steradians, a disk of
// radius t / sqrt( π p ) at distance t. The cache stands in for the rest of the path only where that
// footprint covers a voxel, so it never shows its own blocks ( SHaRC's cone test, written for any
// lobe ). A delta bounce ( p = 0 ) never qualifies.
bool CoversRadianceCacheVoxel( RadianceCacheFrame frame, float3 position, float distance, float bouncePdf ) {
    if ( bouncePdf <= 0.0 ) {
        return false;
    }

    return distance * rsqrt( PI * bouncePdf ) >= GetHashGridVoxelSize( GetRadianceCacheGrid( frame ), position );
}

// ---------------------------------------------------------------------------------------------
// The path tracer's side
// ---------------------------------------------------------------------------------------------

// What the cache does for the path being traced: nothing, fill it ( RadianceCache_Comp's update
// paths ), or end paths in it ( the DLSS RR input ).
static const uint kRadianceCacheOff = 0;
static const uint kRadianceCacheUpdate = 1;
static const uint kRadianceCacheQuery = 2;
static uint gRadianceCacheMode = kRadianceCacheOff;

// An update path records its first kRadianceCacheUpdateVertices surfaces; past them it ends in the
// cache where it can, so light keeps bouncing through it frame after frame ( SHaRC's resampling ).
static const uint kRadianceCacheUpdateVertices = 3;

struct RadianceCachePath {
    uint mSlots[kRadianceCacheUpdateVertices];
    SampledSpectrum mThroughput[kRadianceCacheUpdateVertices];
    SampledSpectrum mRadianceBefore[kRadianceCacheUpdateVertices];
    uint mCount;
};
