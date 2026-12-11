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

// Canvas quad upload layout and interpolants. Each record supplies its clip positions, UV
// rectangle, tint and shape parameters for the canvas stages.

#pragma once
#include "Base.slang"
#include "Memory_Helpers.slang"
struct CanvasQuad {
    float4 mPositions[kQuadCornerCount];
    float4 mColor;
    float4 mUv;
    float2 mSize;
    float mRounding;
    float mStroke;
    uint mTextureID;
    uint mKind;
    float mDistanceRange;
    float mPadding;
};
struct CanvasParameters {
    Pointer mQuads;
    uint mSamplerID;
    uint mOffset;
};
MKT_DECLARE_PUSH_CONSTANT( CanvasParameters, parameters );
struct CanvasVaryings {
    float4 mPosition : SV_Position;
    float2 mUv : TEXCOORD0;
    float2 mLocal : TEXCOORD1;
    nointerpolation uint mIndex : TEXCOORD2;
};
