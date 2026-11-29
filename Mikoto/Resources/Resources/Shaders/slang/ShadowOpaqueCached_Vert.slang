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

// Pull mesh geometry and transform it into the selected shadow-map view. Instance transforms,
// skinning and foliage deformation must agree with the color/depth passes.

#include "base/ShadowOpaque_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ShadowDrawParams, parameters );

[shader( "vertex" )]
ShadowOpaqueOutput main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID,
    uint baseInstance : SV_StartInstanceLocation, uint baseVertex : SV_StartVertexLocation ) {
    // Slang makes SV_VertexID mesh-local by subtracting BaseVertex on SPIR-V.
    // Add the indirect base back explicitly so this address needs no mesh record.
    // https://docs.shader-slang.org/en/stable/external/slang/docs/user-guide/a2-01-spirv-target-specific.html#using-sv-instanceid-and-sv-vertexid-with-spir-v-target
    uint positionIndex = vertexID + baseVertex;
    float4 position = ( ( BufferReference<float4> )parameters.mAttributes )[positionIndex];
    return GetOpaqueShadowOutput( position, instanceID + baseInstance, parameters );
}
