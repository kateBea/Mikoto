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

// Moves the frame's texture requests ( base/TextureRequest_Helpers ) to where the processor's copy
// is taken from, and clears them for the next frame.

#include "base/BufferReference.slang"
#include "base/Memory_Helpers.slang"

static const uint kTakeGroupSize = 64;

struct TakeParameters {
    uint64_t mRequests;
    uint64_t mTaken;
    uint mCount;
};

MKT_DECLARE_PUSH_CONSTANT( TakeParameters, parameters );

[shader( "compute" )]
[numthreads( kTakeGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mCount ) {
        return;
    }

    uint offset = thread.x * sizeof( uint );
    StoreBufferValue<uint>( parameters.mTaken, offset, LoadRWBufferValue<uint>( parameters.mRequests, offset ) );
    StoreBufferValue<uint>( parameters.mRequests, offset, 0 );
}
