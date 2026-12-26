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

// The editor's interface: ImGui's triangles, and its letters drawn from their curves.

#pragma once

#include "Base.slang"
#include "Memory_Helpers.slang"

// Matches ImDrawVert: position, texture coordinates and colour.
static const uint kImGuiVertexStride = 20;
static const uint kImGuiCoordinateOffset = 8;
static const uint kImGuiColorOffset = 16;

// A letter's texture coordinates name its glyph: two per glyph from here on, plus the place in its
// box from 0 to 1 ( CurveFontLoader ). Pictures end at 1.
static const float kImGuiGlyphCoordinate = 2.0;
static const float kImGuiGlyphSpan = 2.0;
static const uint kImGuiNoGlyph = ~0u;

// Matches ImageChannels.
static const uint kImGuiAllChannels = 0;
static const uint kImGuiRedChannel = 1;
static const uint kImGuiGreenChannel = 2;
static const uint kImGuiBlueChannel = 3;
static const uint kImGuiAlphaChannel = 4;
static const uint kImGuiOpaqueColor = 5;

// Matches ImageEncoding.
static const uint kImGuiLinearColor = 1;
static const uint kImGuiNormalMap = 2;
static const uint kImGuiSingleChannel = 3;

// Matches CurveGlyph.
struct ImGuiGlyph {
    float4 mBounds;         // its box in ems: left, bottom, right, top
    float4 mBandTransform;
    uint4 mBands;           // first header texel ( x, y ), last band ( x, y )
    uint mPage;             // kImGuiNoGlyph while it has no curves
    uint mPadding0;
    uint mPadding1;
    uint mPadding2;
};

// Matches ImGuiParameters.
struct ImGuiParameters {
    Pointer mVertices;
    Pointer mGlyphs;
    Pointer mPages;         // two textures a page: curves, bands
    float2 mScale;          // from the window's points to clip space
    float2 mTranslation;
    uint mTextureID;
    uint mSamplerID;
    uint mChannels;
    uint mEncoding;
};
MKT_DECLARE_PUSH_CONSTANT( ImGuiParameters, parameters );

struct ImGuiVaryings {
    float4 mPosition : SV_Position;
    float4 mColor : COLOR0;
    float2 mUv : TEXCOORD0;                     // letters: ems
    nointerpolation uint mGlyph : TEXCOORD1;    // kImGuiNoGlyph for pictures and shapes
};
