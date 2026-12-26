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

// Opaque casters that never move their vertices, for the pages of the sun's virtual shadow map.

#include "base/ShadowPagesCaster.slang"

MKT_DECLARE_PUSH_CONSTANT( ShadowDrawParams, parameters );

[shader( "vertex" )]
ShadowPagesVertex main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID,
    uint baseInstance : SV_StartInstanceLocation, uint baseVertex : SV_StartVertexLocation ) {
    float4 position = float4( PullFloat3( parameters.mPositions, vertexID + baseVertex ), 1.0 );
    return GetShadowPagesVertex( GetOpaqueDirectionalShadowOutput( position, instanceID + baseInstance, parameters ), parameters );
}
