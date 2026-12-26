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

// Visibility-buffer depth pass on the vertex path: every class without mesh shaders, and the
// blended instances, whose draws must keep their back-to-front order. The fragment stage packs
// the instance slot with SV_PrimitiveID, the triangle's index in its
// mesh, moved on by the first triangle of the level of detail drawn.

#include "base/VisibilityBufferRaster_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( VisibilityDrawParams, parameters );

[shader( "vertex" )]
VisibilityVertexOutput main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID, uint baseInstance : SV_StartInstanceLocation ) {
    GeometryInstance mesh = LoadDrawInstance( parameters.mScene, parameters.mInstances, baseInstance + instanceID );

    // The indexed draw supplies the mesh-local vertex index.
    return GetVisibilityVertex( vertexID, mesh, parameters );
}
