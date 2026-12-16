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

// Writes the DBuffer mesh decal's ID; its opacity is the DBuffer pass's to evaluate. Back faces of
// single-sided materials leave the surface beneath to the next mesh decal.

#include "base/DecalMeshId_Helpers.slang"
#include "base/Material_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( DecalMeshIdParams, parameters );

[shader( "fragment" )]
uint2 main( DecalMeshIdVertexOutput input, uint triangle : SV_PrimitiveID, bool frontFacing : SV_IsFrontFace ) : SV_Target0 {
    if ( MaterialBackfaceDiscard( input.mFaceFlags, frontFacing ) ) {
        discard;
    }

    return PackDecalMeshId( parameters.mSlot, triangle );
}
