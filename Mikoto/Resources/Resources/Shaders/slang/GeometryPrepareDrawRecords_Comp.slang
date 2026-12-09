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

#include "base/Material_Helpers.slang"

// Mirrored by the dispatch divisor in GeometryCullModule::RegisterSceneUploadPass.
static const uint kDrawRecordGroupSize = 64;

struct DrawRecordParameters {
    BufferReference<MeshGeometryInfo> mInstances;
    BufferReference<uint2> mDrawInstances;
    RWBufferReference<MeshGeometryInfo> mOutput;
    uint mCount;
    uint mFoliageWindEnabled;
};
MKT_DECLARE_PUSH_CONSTANT( DrawRecordParameters, parameters );

[shader( "compute" )]
[numthreads( kDrawRecordGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = thread.x;

    if ( index >= parameters.mCount ) {
        return;
    }

    // The CPU draw map refers to persistent instance slots. Resolve it once,
    // retaining every identity, deformation address and material/foliage value.
    // Output order is not compacted: all indirect command firstInstance values
    // must continue to address the same instances after culling or sorting.
    uint2 draw = parameters.mDrawInstances[index];
    MeshGeometryInfo mesh = parameters.mInstances[draw.x];
    mesh.mFaceFlags |= draw.y;
    // Wind settings belong to a view; changing them must not rewrite the world's
    // stable instance data while another view still uses that deformation.
    if ( parameters.mFoliageWindEnabled == 0 ) {
        mesh.mFoliageMotion = 0;
        mesh.mFoliageShape = 0;
        mesh.mFoliageWind = 0;
    }
    parameters.mOutput[index] = mesh;
}
