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

// A flat actor's quad ( sprite, tile, text block, world UI ) for an actor mask.

#include "base/ActorQuad_Helpers.slang"

static const uint kQuadVertices = 6;
static const uint kQuadCorners[kQuadVertices] = { 0, 1, 2, 0, 2, 3 };
static const float2 kCornerCoordinates[4] = { float2( 0, 0 ), float2( 1, 0 ), float2( 1, 1 ), float2( 0, 1 ) };

[shader( "vertex" )]
ActorQuadVaryings main( uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID ) {
    ActorQuad quad = LoadBufferValue<ActorQuad>( parameters.mQuads, instanceID * sizeof( ActorQuad ) );
    uint corner = kQuadCorners[vertexID];

    ActorQuadVaryings output;
    output.mPosition = quad.mPositions[corner];
    output.mUv = lerp( quad.mUv.xy, quad.mUv.zw, kCornerCoordinates[corner] );
    output.mValue = quad.mValue;
    output.mTexture = quad.mTexture;
    return output;
}
