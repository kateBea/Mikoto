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

// A world-space cache of bounced light, after NVIDIA's SHaRC ( spatially hashed radiance cache ) and Bevy
// Solari's world cache: a hash grid of voxels ( HashGrid.slang ), each holding the radiance surfaces in it
// reflect. Sparse paths fill it ( RadianceCache_Comp, update ), each frame's sums are blended into the stored
// values ( resolve ), and paths end in it once a bounce has spread wide enough to land on a whole voxel
// ( query, PathTracing_RadianceCache ): the path tracer's with a denoiser, and raster's indirect light.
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
    uint mUpdateBlock;   // one update path per block of this many pixels, squared
};

struct RadianceCacheEntry {
    float3 mRadiance;
    uint mState;// RadianceCacheState
};

/** What a voxel remembers beside its light. */
struct RadianceCacheState {
    uint mFrames;    // blended so far
    uint mRank;      // the earliest bounce that reaches it: 0 where the camera sees it
    uint mStale;     // frames since the last sample
    float mLuminance;// of the last few frames, to notice when light goes on or off

    static RadianceCacheState Unpack( uint packed ) {
        RadianceCacheState state;
        state.mFrames = packed & 0x3fu;
        state.mRank = ( packed >> 6 ) & 0x3u;
        state.mStale = ( packed >> 8 ) & 0xffu;
        state.mLuminance = f16tof32( packed >> 16 );
        return state;
    }

    uint Pack() {
        return mFrames | ( mRank << 6 ) | ( mStale << 8 ) | ( f32tof16( mLuminance ) << 16 );
    }
};

// Voxel sizes: 1/16 m near the camera, doubling per level, about 1/32 of the distance.
static const float kRadianceCacheMinVoxel = 0.0625;
static const float kRadianceCacheVoxelRatio = 1.0 / 32.0;

// Samples are summed as fixed point: kRadianceCacheScale steps per shader unit, each sample
// clamped to kRadianceCacheMaxSample so 400 of them fit a 32-bit sum.
static const float kRadianceCacheScale = 1000.0;
static const float kRadianceCacheMaxSample = 1.0e4;

// A sample count and, above it, a bit for each rank that added samples.
static const uint kRadianceCacheCountMask = 0x00ffffffu;
static const uint kRadianceCacheRankShift = 24;
static const uint kRadianceCacheMaxRank = 2;

// Blending: a voxel averages its last kRadianceCacheMaxFrames frames ( about half a second at
// 60 Hz, SHaRC's sample uses 32 ), and is freed after kRadianceCacheStaleFrames frames unsampled.
static const uint kRadianceCacheMaxFrames = 32;
static const uint kRadianceCacheStaleFrames = 64;
// After this many frames without the samples it had, a voxel takes those of later bounces.
static const uint kRadianceCacheRankPatience = 8;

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

/** Adds light to a voxel. What an early bounce found beats what a later one did: a voxel half inside a wall is
 *  then lit from the side the camera sees. After kajiya's ranks:
 *  https://github.com/EmbarkStudios/kajiya/blob/main/docs/gi-overview.md */
void AddRadianceCacheSample( RadianceCacheFrame frame, uint slot, float3 radiance, uint rank ) {
    RadianceCacheEntry entry = LoadRWBufferValue<RadianceCacheEntry>( frame.mEntries, slot * sizeof( RadianceCacheEntry ) );
    RadianceCacheState state = RadianceCacheState::Unpack( entry.mState );

    if ( state.mFrames != 0u && rank > state.mRank && state.mStale < kRadianceCacheRankPatience ) {
        return;
    }

    uint3 value = uint3( clamp( radiance, 0.0, kRadianceCacheMaxSample ) * kRadianceCacheScale + 0.5 );
    uint offset = slot * sizeof( uint4 );

    [unroll]
    for ( uint channel = 0; channel < 3; ++channel ) {
        if ( value[channel] != 0u ) {
            InterlockedAddBufferUint( frame.mSums, offset + channel * sizeof( uint ), value[channel] );
        }
    }

    InterlockedAddBufferUint( frame.mSums, offset + 3u * sizeof( uint ), 1u );
    InterlockedOrBufferUint( frame.mSums, offset + 3u * sizeof( uint ), 1u << ( kRadianceCacheRankShift + rank ) );
}

/** Moves a lookup within its voxel's size along the surface, so that the edges of voxels average out. */
float3 JitterRadianceCachePosition( RadianceCacheFrame frame, float3 position, float3 normal, float3 random ) {
    float3 offset = ( random - 0.5 ) * GetHashGridVoxelSize( GetRadianceCacheGrid( frame ), position );
    return position + offset - normal * dot( offset, normal );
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

    if ( RadianceCacheState::Unpack( entry.mState ).mFrames == 0u ) {
        return false;
    }

    radiance = entry.mRadiance;
    return true;
}
