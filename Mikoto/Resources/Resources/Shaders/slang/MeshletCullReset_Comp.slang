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

#include "base/Memory_Helpers.slang"

struct Parameters {
    RWBufferReference<uint> mStream;
    BufferReference<uint> mOffsets;
    uint mCount;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kMeshletResetGroupSize = 64;

[shader( "compute" )]
[numthreads( kMeshletResetGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mCount ) {
        return;
    }
    uint offset = parameters.mOffsets[thread.x];
    // Three uint32 words are the Vulkan/D3D12 indirect mesh dispatch ABI.
    // Reset separately: clearing the count inside the append dispatch would race.
    parameters.mStream[offset] = 0;
    parameters.mStream[offset + 1] = 1;
    parameters.mStream[offset + 2] = 1;
    parameters.mStream[offset + 3] = 0;
}
