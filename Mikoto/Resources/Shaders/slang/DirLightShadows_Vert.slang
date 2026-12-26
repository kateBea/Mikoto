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

#pragma once

#include "base/ShadowCoverage_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ShadowDrawParams, parameters );

[shader( "vertex" )]
ShadowVertexOutput main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID, uint baseInstance : SV_StartInstanceLocation ) {
    uint instance = instanceID + baseInstance;
    GeometryInstance mesh = LoadDrawInstance( parameters.mScene, parameters.mInstances, instance );

    // The indexed draw supplies the mesh-local index; fetching the index again
    // would both index twice and defeat the intended hardware vertex reuse.
    return GetCoverageShadowOutput( mesh, vertexID, parameters );
}
