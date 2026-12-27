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

// The last step of base/VirtualCulling.slang: a thread for each cluster of every group that was let through.

#include "base/VirtualCulling.slang"

MKT_DECLARE_PUSH_CONSTANT( VirtualCullParameters, parameters );

[shader( "compute" )]
[numthreads( kVirtualMaxClusters, 1, 1 )]
void main( uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    VirtualCullFrame frame = LoadVirtualCullFrame( parameters.mFrame );
    uint index = group.y * kVirtualGroupRow + group.x;
    if ( index >= min( LoadBufferValue<uint>( GetVirtualHead( frame.mHeads, kVirtualHeadGroups + parameters.mPhase ), 12 ), frame.mGroupCapacity ) ) {
        return;
    }

    uint2 entry = LoadBufferValue<uint2>( frame.mGroups, index * sizeof( uint2 ) );
    GeometrySceneRecord scene = LoadGeometryScene( frame.mScene );
    VirtualInstance whole = LoadCulledInstance( scene, entry.x & kVirtualSlotMask );
    VirtualInstance instance = EnterVirtualPart( scene, whole, FindVirtualPart( scene, whole.mMesh, entry.y ) );
    VirtualGroup owner = LoadVirtualGroup( scene, instance.mMesh, instance.mPart.GetRow( entry.y ) );
    if ( lane >= owner.mClusterCount ) {
        return;
    }

    VirtualCullView view = LoadVirtualCullView( frame, entry.x >> kVirtualViewShift );

    // The group's simpler version is drawn instead where it is enough.
    if ( GetVirtualError( view, instance.mTransform, instance.mScale, owner.mCenter, owner.mRadius, owner.mError ) <= view.mView.mLodError ) {
        return;
    }

    VirtualCluster cluster = LoadVirtualCluster( GetVirtualPage( scene, owner ), lane );

    // The finer version is drawn instead where this one isn't enough.
    if ( cluster.mFinerGroup != kVirtualNoIndex ) {
        // That may be a part's, where the mesh's own clusters begin.
        uint identity = GetVirtualFinerGroup( cluster, instance.mPart, instance.mPartIndex );
        VirtualInstance made = instance;
        if ( instance.mPartIndex == kVirtualNoIndex ) {
            made = EnterVirtualPart( scene, whole, FindVirtualPart( scene, whole.mMesh, identity ) );
        }

        VirtualGroup finer = LoadVirtualGroup( scene, made.mMesh, made.mPart.GetRow( identity ) );
        bool isEnough = GetVirtualError( view, made.mTransform, made.mScale, finer.mCenter, finer.mRadius, finer.mError ) <= view.mView.mLodError;
        if ( !isEnough && finer.mPage != kVirtualNoIndex ) {
            return;
        }
    }

    VisitVirtualCluster( frame, view, instance, cluster, uint2( entry.x, PackVirtualTriangle( entry.y, lane ) ), parameters.mPhase );
}
