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

// Where the Game UI's records are ( GameUiTableBinder ): vertices in pixels, one record per draw, and gradients.

#pragma once

#include "Base.slang"
#include "GameUiDraw.slang"
#include "Memory_Helpers.slang"

struct GameUiVertex {
    float4 mPositionUv;// xy: pixels, zw: texture coordinates ( element position for gradients )
    uint mColor;       // premultiplied RGBA8, red lowest
    uint mPadding[3];
};

struct GameUiParameters {
    Pointer mVertices;
    Pointer mIndices;
    Pointer mDraws;
    Pointer mGradients;
    uint mDraw;
    uint mSamplerID;
    uint mClipMask;
};

MKT_DECLARE_PUSH_CONSTANT( GameUiParameters, parameters );

GameUiDraw LoadGameUiDraw() {
    return ( ( BufferReference<GameUiDraw> )parameters.mDraws )[parameters.mDraw];
}

float4 UnpackGameUiColor( uint color ) {
    return float4( color & 0xFF, ( color >> 8 ) & 0xFF, ( color >> 16 ) & 0xFF, color >> 24 ) / 255.0;
}
