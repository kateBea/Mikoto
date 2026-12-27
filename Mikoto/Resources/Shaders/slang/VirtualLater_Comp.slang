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

// The second phase of base/VirtualCulling.slang: clusters that the last frame's depth hid, against this frame's.

#include "base/VirtualCulling.slang"

MKT_DECLARE_PUSH_CONSTANT( VirtualCullParameters, parameters );

[shader( "compute" )]
[numthreads( kGeometryCullGroupSize, 1, 1 )]
void main( uint thread : SV_DispatchThreadID ) {
    VirtualCullFrame frame = LoadVirtualCullFrame( parameters.mFrame );
    if ( thread >= min( LoadRWBufferValue<uint>( GetVirtualHead( frame.mDraws, kVirtualDrawLater ), 12 ), frame.mLaterCapacity ) ) {
        return;
    }

    uint2 entry = LoadRWBufferValue<uint2>( frame.mClusters, ( GetVirtualLaterStart( frame ) + thread ) * sizeof( uint2 ) );
    GeometrySceneRecord scene = LoadGeometryScene( frame.mScene );
    VirtualInstance instance = LoadCulledInstance( scene, entry.x & kVirtualSlotMask );
    uint identity = GetVirtualTriangleGroup( entry.y );
    instance = EnterVirtualPart( scene, instance, FindVirtualPart( scene, instance.mMesh, identity ) );
    VirtualGroup owner = LoadVirtualGroup( scene, instance.mMesh, instance.mPart.GetRow( identity ) );
    VirtualCluster cluster = LoadVirtualCluster( GetVirtualPage( scene, owner ), GetVirtualTriangleCluster( entry.y ) );
    VisitVirtualCluster( frame, LoadVirtualCullView( frame, entry.x >> kVirtualViewShift ), instance, cluster, entry, parameters.mPhase );
}
