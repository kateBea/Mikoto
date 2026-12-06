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

#include "base/MeshletCull_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( MeshletDebugParameters, parameters );

groupshared MeshletTaskPayload mPayload;
groupshared uint mVisibleJobs;

// The same visibility tests as compute, but compaction stays local to this
// task group and only surviving mesh workgroups are launched. No global stream.
// https://github.khronos.org/Vulkan-Site/features/latest/features/proposals/VK_EXT_mesh_shader.html#_task_shaders
[shader( "amplification" )]
[numthreads( kMeshletTaskGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint lane : SV_GroupIndex ) {
    if ( lane == 0 ) {
        mVisibleJobs = 0;
    }
    GroupMemoryBarrierWithGroupSync();
    if ( IsMeshletJobVisible( parameters, thread.x ) ) {
        uint destination;
        InterlockedAdd( mVisibleJobs, 1, destination );
        mPayload.mJobs[destination] = thread.x;
    }
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh( mVisibleJobs, 1, 1, mPayload );
}
