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

// Draws chosen mesh instances into an actor mask with the scene's projection and deformation.

#pragma once

#include "base/ActorMesh_Helpers.slang"

struct VSInput {
    uint mVertexID : SV_VertexID;
    uint mInstanceIndex : SV_InstanceID;
    uint mBaseInstanceIndex : SV_StartInstanceLocation;
};

struct DrawParams {
    Pointer mScene;
    Pointer mInstances;

    Pointer mCameraBda;
    Pointer mMaterialsPtr;
    uint mBasicSamplerID;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

[shader( "vertex" )]
ActorVertexOutput main( VSInput input ) {
    // One draw per instance, in the order ActorMaskPass wrote them.
    uint instanceIndex = input.mBaseInstanceIndex + input.mInstanceIndex;
    ActorInstance actor = LoadBufferValue<ActorInstance>( parameters.mInstances, instanceIndex * sizeof( ActorInstance ) );
    GeometryInstance mesh = LoadGeometryInstance( LoadGeometryScene( parameters.mScene ), actor.mSlot );

    // The indexed draw supplies the mesh-local index; fetching the index again
    // would both index twice and defeat the intended hardware vertex reuse.
    return GetActorVertex( mesh, input.mVertexID, actor.mValue, LoadBufferValue<CameraInfo>( parameters.mCameraBda, 0 ) );
}
