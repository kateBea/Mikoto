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

// Starts a frame of the world's GPU particle simulation. Initialisation fills the dead list
// with every particle of the pool and empties the counts; every later frame flips the two
// alive lists, so last frame's survivors become the current list, and empties the next one.

#include "base/ParticleGpu.slang"

static const uint kFrameInitialize = 0;

struct FrameParameters {
    Pointer mDeadList;
    Pointer mLiveCounts;
    Pointer mCounters;
    uint mMode;
    uint mCapacity;
    uint mEmitterCapacity;
};
MKT_DECLARE_PUSH_CONSTANT( FrameParameters, parameters );

[shader( "compute" )]
[numthreads( kGpuParticleGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = thread.x;

    if ( parameters.mMode == kFrameInitialize ) {
        if ( index < parameters.mCapacity ) {
            StoreElement<uint>( parameters.mDeadList, index, index );
        }

        // Live and dropped counts of every emitter slot.
        if ( index < parameters.mEmitterCapacity ) {
            StoreElement<uint>( parameters.mLiveCounts, index, 0 );
        }

        // Every particle dead, both alive lists empty, list 0 current.
        if ( index == 0 ) {
            StoreBufferValue<uint4>( parameters.mCounters, 0, uint4( parameters.mCapacity, 0, 0, 0 ) );
        }

        return;
    }

    if ( index == 0 ) {
        uint parity = LoadRWBufferValue<uint>( parameters.mCounters, kCounterParity ) ^ 1;

        StoreBufferValue<uint>( parameters.mCounters, kCounterParity, parity );
        StoreBufferValue<uint>( parameters.mCounters, kCounterAlive + ( parity ^ 1 ) * sizeof( uint ), 0 );
    }
}
