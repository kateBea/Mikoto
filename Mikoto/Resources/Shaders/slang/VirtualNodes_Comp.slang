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

// A round of base/VirtualCulling.slang: the children of every node that the last one let through. Those of a part are the
// roots of its block's trees.

#include "base/VirtualCulling.slang"

MKT_DECLARE_PUSH_CONSTANT( VirtualCullParameters, parameters );

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint thread : SV_DispatchThreadID ) {
    VirtualCullFrame frame = LoadVirtualCullFrame( parameters.mFrame );
    uint64_t head = GetVirtualHead( frame.mHeads, kVirtualHeadNodes + parameters.mPhase * kVirtualRounds + parameters.mRound );
    if ( thread >= min( LoadRWBufferValue<uint>( head, 12 ), frame.mNodeCapacity ) ) {
        return;
    }

    uint part = GetVirtualNodePart( parameters.mPhase, parameters.mRound );
    uint2 entry = LoadRWBufferValue<uint2>( frame.mNodes, ( part * frame.mNodeCapacity + thread ) * sizeof( uint2 ) );
    GeometrySceneRecord scene = LoadGeometryScene( frame.mScene );
    VirtualCullView view = LoadVirtualCullView( frame, entry.x >> kVirtualViewShift );
    VirtualInstance instance = LoadCulledInstance( scene, entry.x & kVirtualSlotMask );

    uint index = entry.y & ( kVirtualPartNodeBit - 1 );
    if ( ( entry.y & kVirtualPartNodeBit ) != 0 ) {
        instance = EnterVirtualPart( scene, instance, index >> kVirtualPartNodeShift );
        index &= ( 1u << kVirtualPartNodeShift ) - 1;
    }

    if ( ( entry.y & kVirtualRetestBit ) != 0 ) {
        VisitVirtualNode( frame, scene, view, instance, entry.x, index, parameters.mPhase, parameters.mRound + 1 );
        return;
    }

    VirtualNode node = LoadVirtualNode( scene, instance, index );
    uint first = node.mFirstChild;
    uint count = node.mChildCount;
    if ( node.IsPart() ) {
        instance = EnterVirtualPart( scene, instance, node.mFirstChild );
        first = 0;
        count = instance.mPart.mRootCount;
    }

    for ( uint child = 0; child < count; ++child ) {
        VisitVirtualNode( frame, scene, view, instance, entry.x, first + child, parameters.mPhase, parameters.mRound + 1 );
    }
}
