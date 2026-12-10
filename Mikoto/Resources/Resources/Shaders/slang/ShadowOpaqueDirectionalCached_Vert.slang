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

#include "base/ShadowOpaque_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ShadowDrawParams, parameters );

[shader( "vertex" )]
ShadowOpaqueDirectionalOutput main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID,
    uint baseInstance : SV_StartInstanceLocation, uint baseVertex : SV_StartVertexLocation ) {
    // Slang exposes mesh-local vertex IDs on both backends. Restore the indirect
    // base vertex to address the chosen shared position stream directly.
    float4 position = ( ( BufferReference<float4> )parameters.mAttributes )[vertexID + baseVertex];
    return GetOpaqueDirectionalShadowOutput( position, instanceID + baseInstance, parameters );
}
