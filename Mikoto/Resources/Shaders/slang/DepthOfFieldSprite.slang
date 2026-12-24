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

// What the two stages of the highlight sprites share.

#pragma once

#include "base/DepthOfField.slang"

struct Parameters {
    Pointer mFrame;
    Pointer mSprites;
    uint mLayer;    // kDofForeground or kDofBackground
    uint mOcclusion;// the background gather's; read for the background only
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

struct DofSpriteVaryings {
    float4 mPosition : SV_Position;
    nointerpolation float3 mColor : COLOR0;
    nointerpolation float3 mCenter : TEXCOORD0;// half-resolution pixels, CoC
};
