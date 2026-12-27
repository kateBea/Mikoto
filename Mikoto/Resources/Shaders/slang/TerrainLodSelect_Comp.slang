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

// One step of the per-view quadtree walk ( base/TerrainLod_Helpers.slang ). Each thread takes
// a node of this step's list: culled nodes are dropped, nodes that still split push their four
// children to the next list, and the rest become patches with their stitching edge mask.
//
// Counters: [ 0, kTerrainMaxLevels ] nodes per step, then one patch count per landscape, then the same of all patches,
// seen or not. Those go to a list of their own while a sun casts shadows ( TerrainShadowPatches_Comp ).

#include "base/Geometry_Types.slang"
#include "base/GeometryOcclusion_Helpers.slang"
#include "base/TerrainLod_Helpers.slang"

struct Parameters {
    Pointer mRecords;
    Pointer mBounds;
    Pointer mGrids;
    Pointer mInput;     // uint4 ( landscape, level, x, z ) per node.
    Pointer mOutput;
    Pointer mCounters;
    Pointer mPatches;   // uint2 per patch.
    Pointer mCamera;
    Pointer mHiZFrame;  // The view's Hi-Z record ( GeometryHiZFrame ), or 0 without occlusion.
    Pointer mAllPatches;// uint2 per patch, or 0 without a sun that casts shadows.
    uint mStep;
    uint mNodeCapacity;
    float mTargetPixels;
    uint mTerrainCount;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) hiZPyramids;

// Nodes hidden behind this frame's seed meshes ( the geometry module's Hi-Z, built before the
// terrain draws ) are dropped with their subtree. The test is GeometryCull_Comp's IsOccluded
// on the node's world box: the farthest Hi-Z depth over the box's screen rectangle, at the level
// where that rectangle spans two texels, against the box's nearest depth. Neighbour stitching
// does not depend on culling ( TerrainLevelAt ), so edges still meet.
bool TerrainNodeOccluded( float3 lower, float3 upper ) {
    if ( parameters.mHiZFrame == 0 ) {
        return false;
    }

    GeometryHiZFrame hiZ = LoadBufferValue<GeometryHiZFrame>( parameters.mHiZFrame, 0 );
    if ( hiZ.mEnabled == 0 || hiZ.mLevelCount == 0 ) {
        return false;
    }

    OcclusionFrame frame;
    frame.mViewProjection = hiZ.mViewProjection;
    frame.mDimensions = hiZ.mDimensions;
    frame.mLevelCount = hiZ.mLevelCount;
    frame.mEnabled = hiZ.mEnabled;

    OcclusionBounds bounds;
    bounds.mCenter = float4( 0.5 * ( lower + upper ), 0.0 );
    bounds.mExtent = float4( 0.5 * ( upper - lower ), 1.0 );

    uint2 minimumPixel;
    uint2 maximumPixel;
    float nearestDepth;
    if ( !GetOcclusionRectangle( bounds, frame, minimumPixel, maximumPixel, nearestDepth ) ) {
        return false;
    }

    float depth = GetFarthestDepth( hiZPyramids[hiZ.mPyramid], frame, minimumPixel, maximumPixel );
    return nearestDepth > depth + kHiZDepthBias;
}

[shader( "compute" )]
[numthreads( kTerrainLodGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= LoadBufferValue<uint>( parameters.mCounters, parameters.mStep * sizeof( uint ) ) ) {
        return;
    }

    uint4 entry = LoadBufferValue<uint4>( parameters.mInput, thread.x * sizeof( uint4 ) );
    uint terrain = entry.x;
    uint level = entry.y & ~kTerrainHiddenNode;
    uint2 node = entry.zw;

    TerrainLodRecord record = LoadBufferValue<TerrainLodRecord>( parameters.mRecords, terrain * sizeof( TerrainLodRecord ) );
    TerrainGrid grid = LoadTerrainGrid( parameters.mGrids, record.mGrid );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    float3 lower;
    float3 upper;
    TerrainNodeBox( grid, parameters.mBounds, record, level, node, lower, upper );

    bool isHidden = ( entry.y & kTerrainHiddenNode ) != 0 || !TerrainBoxVisible( lower - record.mReach, upper + record.mReach, camera ) ||
        TerrainNodeOccluded( lower - record.mReach, upper + record.mReach );
    if ( isHidden && parameters.mAllPatches == 0 ) {
        return;
    }

    if ( TerrainShouldSplit( grid, parameters.mBounds, record, level, node, camera, parameters.mTargetPixels ) ) {
        uint2 children = TerrainNodesAt( record, level - 1 );

        for ( uint child = 0; child < 4; ++child ) {
            uint2 below = node * 2u + uint2( child & 1, child >> 1 );

            if ( any( below >= children ) ) {
                continue;
            }

            uint slot = InterlockedAddBufferUint( parameters.mCounters, ( parameters.mStep + 1 ) * sizeof( uint ), 1u );

            if ( slot < parameters.mNodeCapacity ) {
                StoreBufferValue<uint4>( parameters.mOutput, slot * sizeof( uint4 ), uint4( terrain, ( level - 1 ) | ( isHidden ? kTerrainHiddenNode : 0u ), below ) );
            }
        }

        return;
    }

    // Leaves just outside each edge, at the edge's midpoint. A neighbour one level coarser
    // flags the edge so the patch drops its odd edge vertices onto the coarse grid.
    uint span = 1u << level;
    int2 first = int2( node * span );
    int2 middle = first + int( span / 2u );
    int2 outside[4] = { int2( first.x - 1, middle.y ), int2( first.x + int( span ), middle.y ), int2( middle.x, first.y - 1 ), int2( middle.x, first.y + int( span ) ) };
    uint edges = 0;

    for ( uint side = 0; side < 4; ++side ) {
        int2 leaf = outside[side];

        if ( any( leaf < 0 ) || any( leaf >= int2( record.mLeaves ) ) ) {
            continue;
        }

        if ( TerrainLevelAt( grid, parameters.mBounds, record, uint2( leaf ), camera, parameters.mTargetPixels ) > level ) {
            edges |= 1u << side;
        }
    }

    if ( level + 1 == record.mLevels ) {
        edges |= kTerrainPatchTopLevel;
    }

    if ( parameters.mAllPatches != 0 ) {
        uint place = InterlockedAddBufferUint( parameters.mCounters, ( kTerrainMaxLevels + 1 + parameters.mTerrainCount + terrain ) * sizeof( uint ), 1u );
        if ( place < record.mPatchCapacity ) {
            StoreBufferValue<uint2>( parameters.mAllPatches, ( record.mPatchOffset + place ) * sizeof( uint2 ), PackTerrainPatch( node, level, edges ) );
        }
    }
    if ( isHidden ) {
        return;
    }

    uint slot = InterlockedAddBufferUint( parameters.mCounters, ( kTerrainMaxLevels + 1 + terrain ) * sizeof( uint ), 1u );

    if ( slot < record.mPatchCapacity ) {
        StoreBufferValue<uint2>( parameters.mPatches, ( record.mPatchOffset + slot ) * sizeof( uint2 ), PackTerrainPatch( node, level, edges ) );
    }
}
