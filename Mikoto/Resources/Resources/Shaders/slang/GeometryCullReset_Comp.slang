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

// Resets a stream before culling: one thread per ( draw, view ) writes the draw's command
// template with no instances, and the first thread of each view clears its counters.
//
//   command = { indexCount, 0, firstIndex, vertexOffset, firstInstance + view * instanceStride }

#include "base/Geometry_Types.slang"
#include "base/Memory_Helpers.slang"

struct ResetParameters {
    uint64_t mDraws;    // GeometryDrawRecord
    uint64_t mCommands; // view v starts at v * mCommandStride; the working area comes first
    uint64_t mCounts;   // mCountStride u32 per view, cleared
    uint64_t mStatistics;// camera culling counters, cleared once per frame; 0 = none
    uint mDrawCount;
    uint mCommandStride;
    uint mInstanceStride;
    uint mCountStride;
};
MKT_DECLARE_PUSH_CONSTANT( ResetParameters, parameters );

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint drawIndex = thread.x;
    uint view = thread.y;

    if ( drawIndex == 0 && view == 0 && parameters.mStatistics != 0 ) {
        for ( uint index = 0; index < kGeometryCullStatisticCount; ++index ) {
            ( ( RWBufferReference<uint> )parameters.mStatistics )[index] = 0;
        }
    }

    if ( drawIndex == 0 && parameters.mCounts != 0 ) {
        for ( uint index = 0; index < parameters.mCountStride; ++index ) {
            ( ( RWBufferReference<uint> )parameters.mCounts )[view * parameters.mCountStride + index] = 0;
        }
    }

    if ( drawIndex >= parameters.mDrawCount ) {
        return;
    }

    GeometryDrawRecord draw = LoadBufferValue<GeometryDrawRecord>( parameters.mDraws, drawIndex * sizeof( GeometryDrawRecord ) );

    DrawIndexedIndirectCommand command;
    command.mIndexCount = draw.mIndexCount;
    command.mInstanceCount = 0;
    command.mFirstIndex = draw.mFirstIndex;
    command.mVertexOffset = draw.mVertexOffset;
    command.mFirstInstance = draw.mFirstInstance + view * parameters.mInstanceStride;

    ( ( RWBufferReference<DrawIndexedIndirectCommand> )parameters.mCommands )[view * parameters.mCommandStride + drawIndex] = command;
}
