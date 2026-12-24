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

// Pulls a UI triangle corner from this draw's indices and vertices, applies the element's
// transform and translation in the target's pixels, then the target's projection: an
// orthographic one for the screen, the panel's place in the view for world panels.

#include "base/GameUi_Helpers.slang"

[shader( "vertex" )]
GameUiVaryings main( uint vertexID : SV_VertexID ) {
    GameUiDraw draw = LoadGameUiDraw();

    uint index = ( ( BufferReference<uint> )parameters.mIndices )[draw.mFirstIndex + vertexID];
    GameUiVertex vertex = ( ( BufferReference<GameUiVertex> )parameters.mVertices )[draw.mFirstVertex + index];

    float4 pixel = mul( draw.mTransform, float4( vertex.mPositionUv.xy + draw.mTranslation.xy, 0, 1 ) );

    GameUiVaryings output;
    output.mPosition = mul( draw.mProjection, pixel );
    output.mColor = UnpackGameUiColor( vertex.mColor );
    output.mUv = vertex.mPositionUv.zw;
    output.mPixel = pixel.xy / pixel.w;
    return output;
}
