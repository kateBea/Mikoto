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

// Opaque instances of the visibility-buffer depth passes. Back faces are culled
// by the mesh shader and opaque coverage needs no test, so this shader never
// discards: the hardware keeps early depth testing and writes only the
// (job, record, triangle) identifier of the nearest surface.

#include "base/VisibilityBufferRaster_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( VisibilityDrawParams, parameters );

[shader( "fragment" )]
uint2 main( VisibilityVertexOutput input, uint triangle : SV_PrimitiveID ) : SV_Target0 {
    return PackVisibility( input.mSlot, input.mFirstTriangle + triangle );
}
