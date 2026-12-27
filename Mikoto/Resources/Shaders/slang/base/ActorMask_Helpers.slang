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

// Actor masks ( ActorMaskPass ): every actor drawn as one unsigned integer, its ID when picking or
// its outline's group and style.

#pragma once

#include "Memory_Helpers.slang"

// Matches ActorMaskPass::Instance.
struct ActorInstance {
    uint mSlot; // GeometryScene instance
    uint mValue;
};

// Matches renderer::ActorQuad.
struct ActorQuad {
    float4 mPositions[4]; // clip space: top left, top right, bottom right, bottom left
    float4 mUv;           // left, top, right, bottom
    uint mValue;
    uint mTexture;        // kNoActorTexture for a plain rectangle
    uint mPadding[2];
};

static const uint kNoActorTexture = 0xFFFFFFFFu;

/** The number a mask gives an instance slot, 0 for none. The buffer starts with how many slots it holds. */
uint LoadActorMark( uint64_t marks, uint slot ) {
    return slot < LoadBufferValue<uint>( marks, 0 ) ? LoadBufferValue<uint>( marks, ( slot + 1 ) * sizeof( uint ) ) : 0;
}
