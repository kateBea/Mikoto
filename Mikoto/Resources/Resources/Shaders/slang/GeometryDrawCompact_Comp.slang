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

#include "base/GeometryDraw_Helpers.slang"

struct CompactParameters {
    BufferReference<DrawIndexedIndirectCommand> mCommands;
    BufferReference<uint> mOffsets;
    BufferReference<uint> mCounts;
    RWBufferReference<DrawIndexedIndirectCommand> mOutput;
    uint mCount;
    uint mOpaqueCount;
};
MKT_DECLARE_PUSH_CONSTANT( CompactParameters, parameters );

groupshared uint mPrefix[kGeometryCullGroupSize];

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint local : SV_GroupIndex, uint3 group : SV_GroupID ) {
    uint index = thread.x;
    DrawIndexedIndirectCommand command = ( DrawIndexedIndirectCommand )0;

    if ( index < parameters.mCount ) {
        command = parameters.mCommands[index];
    }

    uint visible = command.mInstanceCount != 0 ? 1u : 0u;
    mPrefix[local] = visible;
    GroupMemoryBarrierWithGroupSync();

    // Inclusive, stable workgroup prefix. Read all old values before any lane
    // updates them; tail lanes participate even though they emit no command.
    for ( uint offset = 1; offset < kGeometryCullGroupSize; offset <<= 1 ) {
        uint preceding = local >= offset ? mPrefix[local - offset] : 0;
        GroupMemoryBarrierWithGroupSync();
        mPrefix[local] += preceding;
        GroupMemoryBarrierWithGroupSync();
    }

    if ( visible == 0 ) {
        return;
    }

    uint destination = parameters.mOffsets[group.x] + mPrefix[local] - 1;
    parameters.mOutput[destination] = command;

    // All and Opaque draw from the stable compacted prefix. Transparent gets a
    // second range at a CPU-known offset so its draw needs no GPU offset readback.
    // firstInstance is copied untouched: picking IDs and skin palettes remain valid.
    if ( index >= parameters.mOpaqueCount ) {
        uint transparentIndex = destination - parameters.mCounts[kGeometryOpaqueCount];
        parameters.mOutput[parameters.mCount + transparentIndex] = command;
    }
}
