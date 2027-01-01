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

// Text without bindless tables: one instance a quad, with everything about its letter in vertex
// attributes, and the textures of one glyph page a draw ( CompatibilityTextModule ).

#pragma once

// Matches CanvasQuadKind.
static const uint kGlyphQuad = 2;
static const uint kColorGlyphQuad = 3;
static const uint kSoftGlyphQuad = 5;

struct TextParameters {
    float2 TargetSize;
    uint IsEncoded; // the target holds encoded colours, not linear ones
    uint Padding;
};

[[vk::binding( 0, 0 )]] ConstantBuffer<TextParameters> text : register( b0 );

struct TextVaryings {
    float4 Position : SV_Position;
    float2 UV : TEXCOORD0; // letters: ems
    float2 Local : TEXCOORD1;
    nointerpolation float4 Color : TEXCOORD2;
    nointerpolation float4 Shape : TEXCOORD3; // size, rounding or outline width, stroke or outer edge
    nointerpolation uint4 Look : TEXCOORD4; // outline colour, kind, inner edge ( float ), unused
    nointerpolation float4 BandTransform : TEXCOORD5;
    nointerpolation uint4 Bands : TEXCOORD6;
    nointerpolation uint2 Strokes : TEXCOORD7; // first curve, count
};
