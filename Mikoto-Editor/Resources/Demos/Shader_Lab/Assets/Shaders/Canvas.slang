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

// The painted texture on its board, with a ring where the brush would touch it.

#include "Mikoto.slang"
#include "Board.slang"

struct Canvas {
    Texture picture;
    float3 center;
    float3 right;
    float3 up;
    float3 brush;// where it is, in pixels, and its radius; no ring without one
    float3 color;
    [Range( 0, 2 )] float light = 0.85;
};
MKT_SHADER_PARAMETERS( Canvas, canvas );

[shader( "vertex" )]
BoardCorner PlaceCorner( uint vertex : SV_VertexID ) {
    return GetBoardCorner( vertex, canvas.center, canvas.right, canvas.up );
}

[shader( "pixel" )]
float4 Shade( BoardCorner corner ) : SV_Target {
    const float2 pixel = corner.uv * float2( canvas.picture.GetSize() );
    const float ring = abs( length( pixel - canvas.brush.xy ) - canvas.brush.z );
    const float3 color = canvas.picture.Sample( corner.uv ).rgb;
    const bool isRing = canvas.brush.z > 0 && ring < 1.5;

    return float4( ( isRing ? canvas.color : color ) * canvas.light, 1 );
}
