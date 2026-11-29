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

#include "base/GeometryOcclusion_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) levels;

struct Parameters {
    BufferReference<OcclusionFrame> mFrame;
    BufferReference<DrawIndexedIndirectCommand> mSource;
    BufferReference<DrawIndexedIndirectCommand> mSeeds;
    BufferReference<OcclusionBounds> mBounds;
    RWBufferReference<DrawIndexedIndirectCommand> mOutput;
    RWBufferReference<DrawIndexedIndirectCommand> mRecovery;
    RWBufferReference<uint> mHistory;
    uint mCount;
    uint mOpaqueCount;
    uint mCountEnabled;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

groupshared uint mVisibleCount;
groupshared uint mOpaqueCount;

bool IsOccluded( OcclusionBounds bounds, OcclusionFrame frame ) {
    uint2 minimumPixel;
    uint2 maximumPixel;
    float nearestDepth;
    if ( !GetOcclusionRectangle( bounds, frame, minimumPixel, maximumPixel, nearestDepth ) ) {
        return false;
    }

    // Choose a level whose 2x2 integer footprint covers the ENTIRE rectangle.
    // Explicit max of its four texels handles both alignment and odd image sizes.
    uint2 extent = maximumPixel - minimumPixel + 1;
    uint level = min( uint( ceil( log2( float( max( extent.x, extent.y ) ) ) ) ), frame.mLevelCount - 1 );
    uint2 first = minimumPixel >> level;
    uint2 last = maximumPixel >> level;
    uint texture = frame.mLevels[level];
    float depth = levels[NonUniformResourceIndex( texture )].Load( int3( first, 0 ) );
    depth = max( depth, levels[NonUniformResourceIndex( texture )].Load( int3( uint2( last.x, first.y ), 0 ) ) );
    depth = max( depth, levels[NonUniformResourceIndex( texture )].Load( int3( uint2( first.x, last.y ), 0 ) ) );
    depth = max( depth, levels[NonUniformResourceIndex( texture )].Load( int3( last, 0 ) ) );
    return nearestDepth > depth + kHiZDepthBias;
}

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint local : SV_GroupIndex, uint3 group : SV_GroupID ) {
    if ( local == 0 ) {
        mVisibleCount = 0;
        mOpaqueCount = 0;
    }
    GroupMemoryBarrierWithGroupSync();

    uint index = thread.x;
    if ( index < parameters.mCount ) {
        OcclusionFrame frame = parameters.mFrame[0];
        DrawIndexedIndirectCommand command = parameters.mSource[index];
        bool visible = command.mInstanceCount != 0;
        if ( visible && frame.mEnabled != 0 ) {
            visible = !IsOccluded( parameters.mBounds[index], frame );
        }
        parameters.mHistory[index] = visible ? 1u : 0u;
        if ( !visible ) {
            command.mInstanceCount = 0;
        }
        parameters.mOutput[index] = command;

        // Only newly recovered commands need another depth draw. The final color
        // stream contains the full visible union, in its original transparent order.
        if ( parameters.mSeeds[index].mInstanceCount != 0 ) {
            command.mInstanceCount = 0;
        }
        parameters.mRecovery[index] = command;
        if ( visible ) {
            InterlockedAdd( mVisibleCount, 1 );
            if ( index < parameters.mOpaqueCount ) {
                InterlockedAdd( mOpaqueCount, 1 );
            }
        }
    }
    GroupMemoryBarrierWithGroupSync();

    if ( local == 0 && parameters.mCountEnabled != 0 ) {
        RWBufferReference<uint2> totals = ( RWBufferReference<uint2> )(
            parameters.mOutput.address + GetGeometryGroupCountOffset( parameters.mCount ) );
        totals[group.x] = uint2( mVisibleCount, mOpaqueCount );
    }
}
