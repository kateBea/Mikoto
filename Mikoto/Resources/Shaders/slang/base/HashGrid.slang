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

// A world-space hash grid ( after NVIDIA SHaRC's HashGridCommon ): voxels that grow with distance
// from the camera, stored sparsely in a table of 32-bit keys. The radiance cache
// ( RadianceCache.slang ) and path guiding ( PathGuiding.slang ) keep their data per slot.
//
// Level l covers mMinVoxel · 2^l, the level chosen so a voxel spans about mVoxelRatio of its
// distance. The key is the voxel's cell, its level and the face its surface's normal points along
// ( one of six ), so the two sides of a thin wall stay apart. Keys hash to a window of
// kHashGridProbeWindow slots, searched in full; a slot is claimed by compare-and-swap.

#pragma once

#include "BufferReference.slang"

struct HashGrid {
    float3 mCamera;   // the position the voxel levels follow
    uint mCapacity;   // slots, a power of two
    uint64_t mKeys;   // a uint per slot, zero when free
    float mMinVoxel;  // the voxel size near the camera
    float mVoxelRatio;// voxel size over distance farther out
};

static const uint kHashGridInvalid = 0xffffffffu;
static const uint kHashGridProbeWindow = 8;
static const uint kHashGridMaxLevel = 15;

// PCG hash ( Jarzynski and Olano, "Hash Functions for GPU Rendering", JCGT 2020 ).
uint HashGridHash( uint value ) {
    uint state = value * 747796405u + 2891336453u;
    uint word = ( ( state >> ( ( state >> 28u ) + 4u ) ) ^ state ) * 277803737u;
    return ( word >> 22u ) ^ word;
}

uint GetHashGridLevel( HashGrid grid, float3 position ) {
    float distance = length( position - grid.mCamera );
    float ratio = max( distance * grid.mVoxelRatio / grid.mMinVoxel, 1.0 );
    return min( uint( floor( log2( ratio ) ) ), kHashGridMaxLevel );
}

float GetHashGridVoxelSize( HashGrid grid, float3 position ) {
    return grid.mMinVoxel * exp2( float( GetHashGridLevel( grid, position ) ) );
}

// The face a normal points along most: 0–5 for +x, −x, +y, −y, +z, −z.
uint GetHashGridFace( float3 normal ) {
    float3 magnitude = abs( normal );
    uint axis = magnitude.x >= magnitude.y && magnitude.x >= magnitude.z ? 0u : ( magnitude.y >= magnitude.z ? 1u : 2u );
    return axis * 2u + ( normal[axis] < 0.0 ? 1u : 0u );
}

struct HashGridKey {
    uint mSlot;// the first slot of its window
    uint mKey; // the stored key, never zero
};

HashGridKey GetHashGridKey( HashGrid grid, float3 position, float3 normal ) {
    uint level = GetHashGridLevel( grid, position );
    int3 cell = int3( floor( position / ( grid.mMinVoxel * exp2( float( level ) ) ) ) );
    uint tag = level | ( GetHashGridFace( normal ) << 4u );

    // Two independent chains over the same words: one picks the window, the other is the key.
    uint slotHash = HashGridHash( HashGridHash( HashGridHash( HashGridHash( uint( cell.x ) ) + uint( cell.y ) ) + uint( cell.z ) ) + tag );
    uint keyHash = HashGridHash( HashGridHash( HashGridHash( HashGridHash( tag ^ 0x9e3779b9u ) + uint( cell.z ) ) + uint( cell.y ) ) + uint( cell.x ) );

    HashGridKey key;
    key.mSlot = slotHash & ( grid.mCapacity - 1u ) & ~( kHashGridProbeWindow - 1u );
    key.mKey = max( keyHash, 1u );
    return key;
}

uint FindHashGridSlot( HashGrid grid, HashGridKey key ) {
    for ( uint probe = 0; probe < kHashGridProbeWindow; ++probe ) {
        uint slot = key.mSlot + probe;

        if ( LoadRWBufferValue<uint>( grid.mKeys, slot * sizeof( uint ) ) == key.mKey ) {
            return slot;
        }
    }

    return kHashGridInvalid;
}

// The key's slot, claimed if it has none. Freed slots leave holes in a window, so the whole window
// is searched before claiming; two threads claiming the same new key at once may each get a slot,
// which only splits its data.
uint InsertHashGridSlot( HashGrid grid, HashGridKey key ) {
    uint found = FindHashGridSlot( grid, key );

    if ( found != kHashGridInvalid ) {
        return found;
    }

    for ( uint probe = 0; probe < kHashGridProbeWindow; ++probe ) {
        uint slot = key.mSlot + probe;
        uint previous = InterlockedCompareExchangeBufferUint( grid.mKeys, slot * sizeof( uint ), 0u, key.mKey );

        if ( previous == 0u || previous == key.mKey ) {
            return slot;
        }
    }

    return kHashGridInvalid;
}
