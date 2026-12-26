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

// Puts the view's decals into the clusters their boxes touch ( base/ClusterLists_Helpers ): one lane
// per decal and depth slice. The records are in sort order, and so are the lists once sorted.

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/ClusterLists_Helpers.slang"
#include "base/Decal_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ClusterListParameters, parameters );

struct ClusterDecal : IClusterItem {
    float3 mCenter;
    float3 mAxes[3];// half a side each, in view space

    float3 GetCenter() {
        return mCenter;
    }

    float3 GetExtent() {
        return abs( mAxes[0] ) + abs( mAxes[1] ) + abs( mAxes[2] );
    }

    bool Touches( ClusterBounds cluster ) {
        return BoxTouchesCluster( mCenter, mAxes, GetExtent(), cluster );
    }
};

[shader( "compute" )]
[numthreads( kClusterListGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = thread.x / parameters.mGrid.z;
    uint slice = thread.x % parameters.mGrid.z;

    if ( index >= parameters.mItemCount ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    DecalRecord decal = LoadDecalRecord( LoadDecalFrame( parameters.mItems ), index );

    ClusterDecal item;
    item.mCenter = mul( camera.mViewMatrix, float4( decal.mCenter.xyz, 1.0 ) ).xyz;
    for ( uint axis = 0; axis < 3; ++axis ) {
        item.mAxes[axis] = mul( camera.mViewMatrix, float4( decal.mHalfAxes[axis].xyz, 0.0 ) ).xyz;
    }

    BinClusterItem( parameters, camera, item, index, slice );
}
