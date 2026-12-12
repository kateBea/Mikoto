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

// Bitonic sort of a view's alpha list, back to front ( Batcher, "Sorting networks and their
// applications", 1968 ). Keys are distances along the view as float bits, which order like
// the floats for non-negative values. Entries past the list count read as key 0, so they
// sink to the end of a descending sort and the list needs no padding.
//
// A network of n entries runs, for every stage size s = 2, 4, ..., n, the strides s/2 down
// to 1; at stride d an entry i is compared with i + d, and the pair is put in descending
// order when ( i & s ) == 0, ascending otherwise. Strides inside one group's block of
// kParticleSortBlock entries run in group shared memory; larger strides run one per pass.

#include "base/Particle.slang"

static const uint kParticleSortThreads = 512;
static const uint kParticleSortBlock = kParticleSortThreads * 2;

static const uint kSortLocal = 0; // Every stage up to the block size.
static const uint kSortMerge = 1; // One stage, strides inside a block.
static const uint kSortGlobal = 2;// One stage and one stride, across blocks.

struct SortParameters {
    Pointer mKeys;
    Pointer mArguments;
    uint mMode;
    uint mStage;
    uint mStride;
};
MKT_DECLARE_PUSH_CONSTANT( SortParameters, parameters );

groupshared uint2 sKeys[kParticleSortBlock];

uint GetCount() {
    return LoadBufferValue<uint>( parameters.mArguments, kParticleAlphaInstances );
}

uint2 LoadKey( uint index, uint count ) {
    return index < count ? LoadRWBufferValue<uint2>( parameters.mKeys, index * sizeof( uint2 ) ) : uint2( 0, 0 );
}

void StoreKey( uint index, uint2 key ) {
    StoreBufferValue<uint2>( parameters.mKeys, index * sizeof( uint2 ), key );
}

// The pair a thread compares at a stride: the lower index of each pair, then its partner.
uint2 GetPair( uint thread, uint stride ) {
    uint low = 2 * stride * ( thread / stride ) + thread % stride;
    return uint2( low, low + stride );
}

bool IsOutOfOrder( uint2 a, uint2 b, uint index, uint stage ) {
    bool descending = ( index & stage ) == 0;
    return descending ? a.x < b.x : a.x > b.x;
}

void SortStepShared( uint thread, uint base, uint stage, uint stride ) {
    uint2 pair = GetPair( thread, stride );
    uint2 a = sKeys[pair.x];
    uint2 b = sKeys[pair.y];

    if ( IsOutOfOrder( a, b, base + pair.x, stage ) ) {
        sKeys[pair.x] = b;
        sKeys[pair.y] = a;
    }

    GroupMemoryBarrierWithGroupSync();
}

[shader( "compute" )]
[numthreads( kParticleSortThreads, 1, 1 )]
void main( uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint3 thread : SV_DispatchThreadID ) {
    uint count = GetCount();

    if ( parameters.mMode == kSortGlobal ) {
        uint2 pair = GetPair( thread.x, parameters.mStride );
        uint2 a = LoadKey( pair.x, count );
        uint2 b = LoadKey( pair.y, count );

        if ( IsOutOfOrder( a, b, pair.x, parameters.mStage ) ) {
            StoreKey( pair.x, b );
            StoreKey( pair.y, a );
        }
        else {
            // Entries past the count become explicit keys, as the next passes read them.
            StoreKey( pair.x, a );
            StoreKey( pair.y, b );
        }

        return;
    }

    uint base = group.x * kParticleSortBlock;
    sKeys[local.x] = LoadKey( base + local.x, count );
    sKeys[local.x + kParticleSortThreads] = LoadKey( base + local.x + kParticleSortThreads, count );
    GroupMemoryBarrierWithGroupSync();

    if ( parameters.mMode == kSortLocal ) {
        for ( uint stage = 2; stage <= kParticleSortBlock; stage <<= 1 ) {
            for ( uint stride = stage >> 1; stride > 0; stride >>= 1 ) {
                SortStepShared( local.x, base, stage, stride );
            }
        }
    }
    else {
        for ( uint stride = kParticleSortBlock >> 1; stride > 0; stride >>= 1 ) {
            SortStepShared( local.x, base, parameters.mStage, stride );
        }
    }

    StoreKey( base + local.x, sKeys[local.x] );
    StoreKey( base + local.x + kParticleSortThreads, sKeys[local.x + kParticleSortThreads] );
}
