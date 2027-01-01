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

#include "base/CompatibilityCanvas.slang"
#include "../../slang/base/SlugDilate.slang"

// Matches FixedCanvasQuad.
struct CanvasQuadInput {
    [[vk::location( 0 )]] float4 Origin : TEXCOORD0;
    [[vk::location( 1 )]] float4 Right : TEXCOORD1;
    [[vk::location( 2 )]] float4 Opposite : TEXCOORD2;
    [[vk::location( 3 )]] float4 Down : TEXCOORD3;
    [[vk::location( 4 )]] float4 Color : TEXCOORD4;
    [[vk::location( 5 )]] float4 UV : TEXCOORD5;
    [[vk::location( 6 )]] float4 Shape : TEXCOORD6;
    [[vk::location( 7 )]] uint4 Look : TEXCOORD7;
    [[vk::location( 8 )]] float4 BandTransform : TEXCOORD8;
    [[vk::location( 9 )]] uint4 Bands : TEXCOORD9;
    [[vk::location( 10 )]] uint2 Strokes : TEXCOORD10;
};

[shader( "vertex" )]
CanvasVaryings main( CanvasQuadInput quad, uint vertexID : SV_VertexID ) {
    // Two triangles: corners 0, 1, 2 and 0, 2, 3 of origin, right, opposite and down.
    bool isRight = vertexID == 1u || vertexID == 2u || vertexID == 4u;
    bool isDown = vertexID == 2u || vertexID == 4u || vertexID == 5u;
    float2 local = float2( isRight ? 1.0 : 0.0, isDown ? 1.0 : 0.0 );

    CanvasVaryings output;
    output.Position = isDown ? ( isRight ? quad.Opposite : quad.Down ) : ( isRight ? quad.Right : quad.Origin );
    output.UV = lerp( quad.UV.xy, quad.UV.zw, local );
    output.Local = local;
    output.Color = quad.Color;
    output.Shape = quad.Shape;
    output.Look = quad.Look;
    output.BandTransform = quad.BandTransform;
    output.Bands = quad.Bands;
    output.Strokes = quad.Strokes;
    output.Rectangle = quad.UV;

    if ( quad.Look.y == kGlyphQuad || quad.Look.y == kSoftGlyphQuad ) {
        GrowGlyphQuad( quad.Origin, quad.Right, quad.Down, quad.Shape.xy, quad.UV, canvas.TargetSize, local, output.Position, output.UV );
    }

    return output;
}
