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

// One full-image step of the UI's layers: a rectangle of a target filled from a layer, moved,
// scaled and filtered. Mirrored by GameUiReplay; filters by ui::UiFilter in Ui/UiTypes.hh.

#pragma once

#include "Base.slang"
#include "Memory_Helpers.slang"

static const uint kGameUiNoFilter = 0xFFFFFFFF;

// GameUiFilterParameters::mMode, as GameUiReplay::FilterMode.
static const uint kGameUiFilterColor = 0; // copy, through a colour matrix if there is one
static const uint kGameUiFilterBlur = 1;
static const uint kGameUiFilterShadow = 2;
static const uint kGameUiFilterMask = 3;

struct GameUiFilter {
    float4x4 mMatrix;// applied to a premultiplied colour, so its constant column scales with alpha
    float4 mColor;   // a shadow's, premultiplied
    float2 mOffset;
    float mSigma;
    uint mKind;
};

struct GameUiFilterParameters {
    float4 mRectangle;// target pixels: min x, min y, max x, max y
    float4 mBounds;   // source pixels that may be read

    // Source position of a target pixel: pixel * scale + offset.
    float2 mScale;
    float2 mOffset;

    float2 mTargetSize;
    float2 mDirection;// a blur's, one axis

    Pointer mFilters;
    uint mFilter;
    uint mMode;

    uint mSource;
    uint mSecond;// the mask image, or the clip mask when compositing
    uint mSamplerID;
    uint mClipLevel;
    float mSigma;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( GameUiFilterParameters, parameters );
