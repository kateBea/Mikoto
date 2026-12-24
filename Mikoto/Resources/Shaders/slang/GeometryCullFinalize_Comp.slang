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

// Finalizes a culled stream: one thread per ( draw, view ) moves its working command into the
// view's output area, which holds three segments at the draw table's segment starts s0..s3:
//
//   compacting ( indirect count )   non-empty commands of segment k at s_k + atomic counts[ k ]
//   fixed                           every command at its own index, empty ones included
//   camera blend segment            command of rank r ( back to front ) at s2 + r
//
// The first thread also turns the meshlet job counts into task-shader dispatch arguments.

#include "base/Geometry_Types.slang"
#include "base/Memory_Helpers.slang"

static const uint kFinalizeCompactBit = 1u << 0;
static const uint kFinalizeBlendOrderBit = 1u << 1;

struct FinalizeParameters {
    uint64_t mDraws;     // GeometryDrawRecord
    uint64_t mCommands;  // per view: working area, then output area
    uint64_t mCounts;    // 4 u32 per view: segment counts
    uint64_t mBlendOrder;// draw index per blend rank
    uint64_t mJobCounts; // u32 per class, 0 = vertex path
    uint64_t mJobs;      // class regions: GeometryJobHeader, then the jobs
    uint64_t mCullView;  // for the task shader
    uint4 mSegments;     // first draw of each segment, then the end
    uint mDrawCount;
    uint mCommandStride;
    uint mFlags;
    uint mJobCapacity;
    uint mJobFlags;      // kGeometryJobHiZBit when the stream's depth pyramid exists
    uint3 mPadding;
};
MKT_DECLARE_PUSH_CONSTANT( FinalizeParameters, parameters );

uint GetSegment( uint drawIndex ) {
    return drawIndex < parameters.mSegments.y ? 0 : drawIndex < parameters.mSegments.z ? 1 : 2;
}

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = thread.x;
    uint view = thread.y;

    // Task dispatch arguments: groups = jobs, folded into two dimensions past the 65535 limit.
    if ( index == 0 && view == 0 && parameters.mJobCounts != 0 ) {
        for ( uint geometryClass = 0; geometryClass < 2; ++geometryClass ) {
            uint jobs = min( LoadBufferValue<uint>( parameters.mJobCounts, geometryClass * sizeof( uint ) ), parameters.mJobCapacity );

            GeometryJobHeader header;
            header.mGroupsX = min( jobs, kGeometryMaxDispatchGroups );
            header.mGroupsY = ( jobs + kGeometryMaxDispatchGroups - 1 ) / kGeometryMaxDispatchGroups;
            header.mGroupsZ = 1;
            header.mJobCount = jobs;
            header.mCullView = parameters.mCullView;
            header.mFlags = parameters.mJobFlags;
            header.mPadding = 0;

            ( ( RWBufferReference<GeometryJobHeader> )( parameters.mJobs + geometryClass * GetGeometryJobRegionBytes( parameters.mJobCapacity ) ) )[0] = header;
        }
    }

    if ( index >= parameters.mDrawCount ) {
        return;
    }

    uint64_t working = parameters.mCommands + view * parameters.mCommandStride * sizeof( DrawIndexedIndirectCommand );
    RWBufferReference<DrawIndexedIndirectCommand> output = ( RWBufferReference<DrawIndexedIndirectCommand> )(
        working + parameters.mDrawCount * sizeof( DrawIndexedIndirectCommand ) );
    uint segment = GetSegment( index );

    if ( segment == 2 && ( parameters.mFlags & kFinalizeBlendOrderBit ) != 0 ) {
        // Blend keeps every rank, empty or not: its order is the view's sort.
        uint rank = index - parameters.mSegments.z;
        uint source = LoadBufferValue<uint>( parameters.mBlendOrder, rank * sizeof( uint ) );
        output[index] = LoadBufferValue<DrawIndexedIndirectCommand>( working, source * sizeof( DrawIndexedIndirectCommand ) );

        if ( rank == 0 && parameters.mCounts != 0 ) {
            ( ( RWBufferReference<uint> )parameters.mCounts )[view * 4 + 2] = parameters.mSegments.w - parameters.mSegments.z;
        }

        return;
    }

    DrawIndexedIndirectCommand command = LoadBufferValue<DrawIndexedIndirectCommand>( working, index * sizeof( DrawIndexedIndirectCommand ) );
    GeometryDrawRecord draw = LoadBufferValue<GeometryDrawRecord>( parameters.mDraws, index * sizeof( GeometryDrawRecord ) );
    command.mInstanceCount = min( command.mInstanceCount, draw.mCapacity );

    if ( ( parameters.mFlags & kFinalizeCompactBit ) == 0 ) {
        output[index] = command;
        return;
    }

    if ( command.mInstanceCount == 0 ) {
        return;
    }

    uint place = InterlockedAddBufferUint( parameters.mCounts, ( view * 4 + segment ) * sizeof( uint ), 1u );
    output[parameters.mSegments[segment] + place] = command;
}
