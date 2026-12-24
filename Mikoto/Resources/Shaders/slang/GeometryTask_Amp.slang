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

// Task shader of every mesh-path geometry pass: one workgroup per meshlet job. Each lane
// tests one of the job's 32 meshlets; survivors are compacted into the payload and launch
// one mesh workgroup each. Only opaque and mask classes take this path: task siblings have
// no rasterization order, so blended draws stay on the vertex path.
// https://microsoft.github.io/DirectX-Specs/d3d/MeshShader.html#rasterization-order

#include "base/GeometryTask_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( GeometryTaskParameters, parameters );

groupshared GeometryTaskPayload sPayload;
groupshared uint sVisibleCount;

[shader( "amplification" )]
[numthreads( kGeometryTaskMeshlets, 1, 1 )]
void main( uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    if ( lane == 0 ) {
        sVisibleCount = 0;
    }

    GroupMemoryBarrierWithGroupSync();

    GeometryJobHeader header = LoadBufferValue<GeometryJobHeader>( parameters.mInstances, 0 );
    uint jobIndex = group.y * kGeometryMaxDispatchGroups + group.x;

    if ( jobIndex < header.mJobCount ) {
        GeometryMeshletJob job = LoadBufferValue<GeometryMeshletJob>( parameters.mInstances, kGeometryJobHeaderBytes + jobIndex * sizeof( GeometryMeshletJob ) );
        GeometryInstance instance = LoadGeometryInstance( LoadGeometryScene( parameters.mScene ), job.mInstance );
        uint meshlet = job.mFirstMeshlet + lane;

        if ( lane == 0 ) {
            sPayload.mSlot = job.mInstance;
        }

        if ( meshlet < instance.mMeshletCount && IsGeometryMeshletVisible( instance, LoadGeometryMeshlet( instance, meshlet ), header ) ) {
            uint destination;
            InterlockedAdd( sVisibleCount, 1, destination );
            sPayload.mMeshlets[destination] = meshlet;
        }
    }

    GroupMemoryBarrierWithGroupSync();

    DispatchMesh( sVisibleCount, 1, 1, sPayload );
}
