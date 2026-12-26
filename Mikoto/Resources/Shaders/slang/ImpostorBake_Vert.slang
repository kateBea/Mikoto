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

// Draws a model into one picture of its impostor: from far away, so without perspective, and as large as
// the sphere around it ( renderer/ThumbnailPasses ).

#include "base/ImpostorBake_Helpers.slang"

[shader( "vertex" )]
ImpostorBakeVertex main( uint vertexID : SV_VertexID ) {
    PreviewDraw draw = ( ( BufferReference<PreviewDraw> )preview.mDraws )[preview.mDrawIndex];
    ImpostorBakeFrame frame = LoadBufferValue<ImpostorBakeFrame>( preview.mScene, 0 );
    uint index = ( ( BufferReference<uint> )draw.mIndices )[vertexID];
    VertexDescription vertex = ( ( BufferReference<VertexDescription> )draw.mVertices )[index];
    ImpostorCamera camera = GetImpostorBakeCamera( frame );

    ImpostorBakeVertex output;
    output.mWorld = mul( draw.mModel, float4( vertex.mPosition, 1.0 ) ).xyz;
    output.mNormal = mul( ( float3x3 )draw.mNormal, vertex.mNormal );
    output.mUv0 = vertex.mUv0;
    output.mUv1 = vertex.mUv1;
    output.mColor = vertex.mColor;

    // Nearest at 0, farthest at 1.
    float3 offset = ( output.mWorld - frame.mSphere.xyz ) / frame.mSphere.w;
    output.mPosition = float4( dot( offset, camera.mRight ), dot( offset, camera.mUp ), 0.5 - 0.5 * dot( offset, camera.mToCamera ), 1.0 );
    return output;
}
