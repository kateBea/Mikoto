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

#include "base/ShadowMesh_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ShadowDrawParams, parameters );

groupshared GeometryMeshDrawRecord mDraw;
groupshared float4x4 mViewProjection;
groupshared GeometryMeshTaskPayload mPayload;
groupshared uint mVisibleJobs;

// Reject light-invisible casters/meshlets before allocating mesh workgroups.
// https://developer.nvidia.com/blog/advanced-api-performance-mesh-shaders/
// Unlike the camera's transparent path, this depth-only pass can compact all
// coverage classes: alpha testing still runs before a shadow depth is accepted.
[shader( "amplification" )]
[numthreads( kGeometryMeshTaskGroupSize, 1, 1 )]
void main( uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    if ( lane == 0 ) {
        mDraw = LoadBufferValue<GeometryMeshDrawRecord>( parameters.mGeometry, 0 );
        uint offset = parameters.mRecord * sizeof( ShadowRecord ) + parameters.mFace * sizeof( float4x4 );
        mViewProjection = LoadBufferValue<float4x4>( parameters.mRecords, offset );
        mVisibleJobs = 0;
    }
    GroupMemoryBarrierWithGroupSync();

    uint job = group.x * kGeometryMeshTaskGroupSize + lane;
    bool visible = false;
    if ( job < mDraw.mDirectGroupsX ) {
        GeometryMeshWork work = GetGeometryMeshDrawWork( mDraw, job );
        if ( IsShadowCasterVisible( mDraw, work, mViewProjection ) ) {
            PrepareGeometryMeshlet( mDraw, work );
            MeshGeometryInfo mesh = LoadMeshGeometry( mDraw.mGeometry, work.mInstance );
            // Bit zero means the indexed position-only stream owns these jobs.
            // A bounded CPU-command overflow clears it and retains every caster.
            visible = !( ( parameters.mPadding & kShadowIndexedPositionBit ) != 0 && IsPositionOnlyShadow( mesh ) ) &&
                IsShadowMeshletVisible( mDraw, work, mesh, mViewProjection );
        }
    }
    // Reserve one range per wave, rather than one atomic per visible meshlet.
    // The group count remains correct on devices with different wave widths.
    uint prefix = WavePrefixCountBits( visible );
    uint count = WaveActiveCountBits( visible );
    uint first = 0;
    if ( WaveIsFirstLane() ) {
        InterlockedAdd( mVisibleJobs, count, first );
    }
    first = WaveReadLaneFirst( first );
    if ( visible ) {
        mPayload.mJobs[first + prefix] = job;
    }
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh( mVisibleJobs, 1, 1, mPayload );
}
