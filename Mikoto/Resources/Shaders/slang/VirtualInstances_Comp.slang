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

// The first step of base/VirtualCulling.slang: one thread for each instance of the partitions that a view may see
// ( GeometryPartitions_Comp ) tests the roots of its trees, one for each level of detail.

#include "base/ImpostorShare.slang"
#include "base/VirtualCulling.slang"

MKT_DECLARE_PUSH_CONSTANT( VirtualCullParameters, parameters );

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint lane : SV_GroupIndex, uint3 group : SV_GroupID ) {
    VirtualCullFrame frame = LoadVirtualCullFrame( parameters.mFrame );
    GeometrySceneRecord scene = LoadGeometryScene( frame.mScene );
    uint slot;
    uint viewIndex;
    if ( !LoadPartitionSlot( scene, frame.mPartitions, group, lane, slot, viewIndex ) || viewIndex >= frame.mViewCount ) {
        return;
    }

    VirtualCullView view = LoadVirtualCullView( frame, viewIndex );
    GeometryInstanceRecord record = LoadGeometryInstanceRecord( scene, slot );
    if ( ( record.mFlags & kGeometryLiveBit ) == 0 || !IsVirtualInstance( view.mView, record, LoadGeometryMeshRecord( scene, record.mMesh ) ) ) {
        return;
    }

    bool isMarked = frame.mMarks != 0;
    if ( isMarked && LoadActorMark( frame.mMarks, slot ) == 0 ) {
        return;
    }

    bool isLeftOut = ( view.mView.mFlags & kGeometryCullStaticActorsBit ) != 0 && ( record.mFlags & kGeometryActorStaticBit ) == 0;
    bool isOnlyShadow = !isMarked && ( record.mFlags & kGeometryShadowOnlyBit ) != 0 && ( frame.mFlags & kVirtualCullLightBit ) == 0;
    if ( isLeftOut || isOnlyShadow || !IsInsideVirtualView( view, record.mCenter, record.mExtent ) || IsCasterLeftOut( scene, view.mView, record ) ) {
        return;
    }

    // Far away there is only the model's card.
    if ( !isMarked && GetImpostorState( scene, record, slot, view.mView ).mShare >= 1.0 ) {
        return;
    }

    VirtualInstance instance = LoadCulledInstance( scene, slot );
    for ( uint root = 0; root < instance.mMesh.mRootCount; ++root ) {
        VisitVirtualNode( frame, scene, view, instance, slot | ( viewIndex << kVirtualViewShift ), root, 0, 0 );
    }
}
