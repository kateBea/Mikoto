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

// Quads in one ordered stream: shapes, sprites, letters and what lies behind letters. Each holds
// its corners in clip space, so screens, world panels and text in the scene share these stages.

#pragma once

#include "Base.slang"
#include "Memory_Helpers.slang"
#include "MaterialGraph_Helpers.slang"

// Matches CanvasQuadKind.
static const uint kCanvasSolidQuad = 0;
static const uint kCanvasSpriteQuad = 1;
static const uint kCanvasGlyphQuad = 2;
static const uint kCanvasColorGlyphQuad = 3;
static const uint kCanvasBlurredQuad = 4;   // frosted glass: the texture blurred where the quad covers it
static const uint kCanvasSoftGlyphQuad = 5; // a letter's shadow or glow
static const uint kCanvasPixelSpriteQuad = 6; // a sprite with hard edges between its pixels

static const uint kCanvasKindMask = 0xFF;
static const uint kCanvasRecordShift = 8;   // above the kind: 1 + the text's record, or 0

// Matches CanvasQuad.
struct CanvasQuad {
    float4 mPositions[kQuadCornerCount];
    float4 mColor;
    float4 mUv;         // letters: the em rectangle
    float2 mSize;       // in the quad's own units, which are square
    float mRounding;    // corner radius; letters: the width of their outline
    float mStroke;      // border width, 0 fills; soft letters: how far the edge reaches out
    uint mTextureID;    // letters: their outline's colour, 8 bits a channel
    uint mKind;
    float mBlur;        // blurred quads: radius in texels; soft letters: how far the edge reaches in
    uint mGlyph;        // letters: their GlyphRecord; sprites: a color that is added, 8 bits a channel
};

// Matches CanvasTextRecord: what a text with a material graph needs beyond its quads.
struct CanvasTextRecord {
    float4x4 mClipToWorld;
    MaterialGraphBinding mGraph;
};

// Matches CanvasParameters.
struct CanvasParameters {
    Pointer mQuads;
    Pointer mGlyphs;
    Pointer mTexts;
    Pointer mCamera;    // for text in the scene; null on screens
    uint mSamplerID;
    uint mOffset;
    float2 mTargetSize;
    uint mIsEncoded;    // the target holds encoded colours, not linear ones
    uint mPadding;
};
MKT_DECLARE_PUSH_CONSTANT( CanvasParameters, parameters );

struct CanvasVaryings {
    float4 mPosition : SV_Position;
    float2 mUv : TEXCOORD0;
    float2 mLocal : TEXCOORD1;
    nointerpolation uint mIndex : TEXCOORD2;
    float3 mWorldPosition : TEXCOORD3;
};
