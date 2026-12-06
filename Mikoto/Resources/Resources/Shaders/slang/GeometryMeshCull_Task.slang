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

#include "base/GeometryMesh_Helpers.slang"

struct Parameters {
    Pointer mMeshDrawPtr;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
groupshared GeometryMeshTaskPayload mPayload;
groupshared uint mVisibleJobs;

[shader( "amplification" )]
[numthreads( kGeometryMeshTaskGroupSize, 1, 1 )]
void main( uint3 group : SV_GroupID, uint lane : SV_GroupIndex ) {
    GeometryMeshDrawRecord record = LoadBufferValue<GeometryMeshDrawRecord>( parameters.mMeshDrawPtr, 0 );
    if ( lane == 0 ) {
        mVisibleJobs = 0;
    }
    GroupMemoryBarrierWithGroupSync();
    uint job = group.x * kGeometryMeshTaskGroupSize + lane;
    if ( IsGeometryMeshJobVisible( record, job ) ) {
        uint destination;
        InterlockedAdd( mVisibleJobs, 1, destination );
        mPayload.mJobs[destination] = job;
    }
    GroupMemoryBarrierWithGroupSync();
    // Only opaque records use this PSO. Ordered materials use mesh-only
    // dispatches because task siblings have no rasterization order.
    // https://microsoft.github.io/DirectX-Specs/d3d/MeshShader.html#rasterization-order
    DispatchMesh( mVisibleJobs, 1, 1, mPayload );
}
