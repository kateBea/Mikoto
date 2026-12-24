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

// A DBuffer mesh decal's triangles, placed exactly as the depth passes place mesh decals: skinned,
// then pulled toward the eye ( kMeshDecalRelativePull ) so the surface it lies on does not hide it.

#include "base/Animation_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/DecalMeshId_Helpers.slang"
#include "base/Geometry_Helpers.slang"
#include "base/Material_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( DecalMeshIdParams, parameters );

[shader( "vertex" )]
DecalMeshIdVertexOutput main( uint vertexID : SV_VertexID ) {
    GeometryInstance mesh = LoadGeometryInstance( LoadGeometryScene( parameters.mScene ), parameters.mSlot );
    const CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );

    // The indexed draw supplies the mesh-local vertex index.
    float4 world = ApplySkinningPosition( PullDepthVertex( mesh, vertexID ), mesh );

    DecalMeshIdVertexOutput output;
    output.mPosition = CameraClipPositionTowardEye( world, camera, kMeshDecalRelativePull, kMeshDecalMinimumPull );
    output.mFaceFlags = mesh.mFaceFlags;
    return output;
}
