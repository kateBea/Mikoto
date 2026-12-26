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

// Which partitions of the world's instances the views of a culling pass may see ( renderer/PartitionCulling ): one thread
// per ( partition, view ). Only the instances of those are tested one by one, a group for each partition. After
// vk_lod_clusters:
// https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/partitions_and_ptlas.md

#include "base/GeometryCulling.slang"

struct Parameters {
    uint64_t mScene;
    uint64_t mViews;     // each begins with a GeometryCullView
    uint64_t mList;      // see kGeometryPartitionHeaderBytes
    uint64_t mStatistics;// camera culling counters, 0 = not counted
    uint mViewStride;
    uint mPartitionCount;
    uint mCapacity;
    uint mMode;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kModeReset = 0;
static const uint kModeCull = 1;
static const uint kModeCullHidden = 2;// also against the depth that is already there

void CountStatistic( uint statistic, uint count ) {
    if ( parameters.mStatistics != 0 ) {
        InterlockedAddBufferUint( parameters.mStatistics, statistic * sizeof( uint ), count );
    }
}

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( parameters.mMode == kModeReset ) {
        if ( thread.x == 0 ) {
            StoreBufferValue<uint4>( parameters.mList, 0, uint4( kGeometryPartitionRow, 0, 1, 0 ) );
        }

        return;
    }

    if ( thread.x >= parameters.mPartitionCount ) {
        return;
    }

    GeometrySceneRecord scene = LoadGeometryScene( parameters.mScene );
    GeometryInstancePartition partition = LoadBufferValue<GeometryInstancePartition>( scene.mPartitions, thread.x * sizeof( GeometryInstancePartition ) );
    if ( partition.mCount == 0 ) {
        return;
    }

    GeometryCullView view = LoadBufferValue<GeometryCullView>( parameters.mViews, thread.y * parameters.mViewStride );
    if ( ( partition.mFlags & kGeometryPartitionUnboundedBit ) == 0 ) {
        if ( !IsBoxInsideView( view, partition.mCenter, partition.mExtent ) || !IsBoxOnDrawnPages( view, partition.mCenter, partition.mExtent ) ) {
            CountStatistic( kGeometryCullStatisticCandidates, partition.mCount );
            return;
        }

        if ( parameters.mMode == kModeCullHidden && IsBoxHidden( LoadBufferValue<GeometryHiZFrame>( view.mHiZFrame, 0 ), partition.mCenter, partition.mExtent ) ) {
            CountStatistic( kGeometryCullStatisticCandidates, partition.mCount );
            CountStatistic( kGeometryCullStatisticInside, partition.mCount );
            CountStatistic( kGeometryCullStatisticOccluded, partition.mCount );
            return;
        }
    }

    uint place = InterlockedAddBufferUint( parameters.mList, 12, 1u );
    if ( place < parameters.mCapacity ) {
        InterlockedMaxBufferUint( parameters.mList, 4, place / kGeometryPartitionRow + 1 );
        StoreBufferValue<uint>( parameters.mList, kGeometryPartitionHeaderBytes + place * sizeof( uint ), thread.x | ( thread.y << kGeometryPartitionViewShift ) );
    }
}
