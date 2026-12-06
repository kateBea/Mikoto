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

// Foundation's compute path classifies surviving meshlet instances into GPU lists:
// https://github.com/lukasino1214/foundation/blob/e59485fd8d89beca76d2677655171bd366d5912e/src/graphics/virtual_geometry/tasks/cull_meshlets.slang
// Mikoto adapts its frustum/Hi-Z rejection and append pattern to stable draw IDs,
// ordinary-Z current-frame Hi-Z, and one bounded indirect-dispatch stream per chunk.
// Hierarchical LOD and software-raster classification are not part of this pass.
[shader( "compute" )]
[numthreads( kMeshletGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint job = thread.x;
    if ( !IsMeshletJobVisible( parameters, job ) ) {
        return;
    }
    RWBufferReference<uint> stream = ( RWBufferReference<uint> )parameters.mVisibleMeshlets;
    uint destination = InterlockedAddBufferUint( parameters.mVisibleMeshlets, 0, 1 );
    stream[kMeshletDispatchHeaderWords + destination] = job;
}
