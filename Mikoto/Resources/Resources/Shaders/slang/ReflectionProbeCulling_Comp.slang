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

// The reflection probes each view cluster touches, one lane per cluster. With at most 64 probes a
// cluster's list is a 64-bit mask, bit i for record i: records are in priority order, so shading
// walks the bits from the lowest ( base/ReflectionProbe_Helpers ), and no cluster can overflow.

#pragma once

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/ClusterBounds_Helpers.slang"
#include "base/ClusteringLights_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/ReflectionProbe_Helpers.slang"

// Matches ReflectionProbeModule::RegisterCulling.
struct CullingParams {
    uint64_t mClusters;// the light clusters: ClusterHeader bounds
    uint64_t mCamera;
    uint64_t mFrame;   // ReflectionProbeFrame
};
MKT_DECLARE_PUSH_CONSTANT( CullingParams, parameters );

static const uint kGroupSize = 64;

bool ProbeTouchesCluster( ReflectionProbeRecord probe, float4x4 view, float3 clusterCenter, float3 clusterHalf ) {
    // The rows take world to the influence frame, p' = R p + t, so its origin is at -R^T t.
    float3 translation = float3( probe.mInfluenceRows[0].w, probe.mInfluenceRows[1].w, probe.mInfluenceRows[2].w );
    float3 center = mul( view, float4( FromProbeAxes( probe.mInfluenceRows, -translation ), 1.0 ) ).xyz;

    if ( ( probe.mFlags & kReflectionProbeSphereBit ) != 0 ) {
        return SphereTouchesCluster( center, probe.mInfluenceExtents.w, clusterCenter, clusterHalf );
    }

    float3 axes[3];
    for ( uint i = 0; i < 3; ++i ) {
        axes[i] = mul( view, float4( probe.mInfluenceRows[i].xyz * probe.mInfluenceExtents[i], 0.0 ) ).xyz;
    }

    return BoxTouchesCluster( center, axes, abs( axes[0] ) + abs( axes[1] ) + abs( axes[2] ), clusterCenter, clusterHalf );
}

[shader( "compute" )]
[numthreads( kGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    ReflectionProbeFrame frame = LoadBufferValue<ReflectionProbeFrame>( parameters.mFrame, 0 );
    uint cluster = thread.x;
    if ( cluster >= frame.mClusterCount ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    ClusterHeader bounds = LoadClusterHeader( parameters.mClusters, cluster );
    float3 clusterCenter = ( bounds.mMinPoint.xyz + bounds.mMaxPoint.xyz ) * 0.5;
    float3 clusterHalf = ( bounds.mMaxPoint.xyz - bounds.mMinPoint.xyz ) * 0.5;
    uint2 mask = uint2( 0 );

    for ( uint index = 0; index < frame.mCount; ++index ) {
        if ( ProbeTouchesCluster( LoadReflectionProbe( frame.mRecords, index ), camera.mViewMatrix, clusterCenter, clusterHalf ) ) {
            mask[index / 32] |= 1u << ( index % 32 );
        }
    }

    StoreBufferValue<uint2>( frame.mClusters, cluster * sizeof( uint2 ), mask );
}
