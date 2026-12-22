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

// What ActorQuad_Vert and ActorQuad_Frag share.

#pragma once

#include "ActorMask_Helpers.slang"
#include "Memory_Helpers.slang"

// Matches ActorMaskPass::DrawQuads.
struct DrawParams {
    Pointer mQuads;
    uint mSampler;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

struct ActorQuadVaryings {
    float2 mUv : TEXCOORD0;
    nointerpolation uint mValue : TEXCOORD1;
    nointerpolation uint mTexture : TEXCOORD2;
    float4 mPosition : SV_Position;
};
