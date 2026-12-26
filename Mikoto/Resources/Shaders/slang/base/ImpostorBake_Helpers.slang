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

// What the passes that photograph a model share ( renderer/ThumbnailPasses ).

#pragma once

#include "Impostor_Helpers.slang"
#include "Thumbnail_Helpers.slang"

// Mirrors ThumbnailPasses::ImpostorBakeFrame.
struct ImpostorBakeFrame {
    float4 mSphere;// around the model
    uint mGrid;
    uint mUpperHalfOnly;
    uint2 mPadding;
};

typedef PreviewVertex ImpostorBakeVertex;

// The picture being drawn: its number stands where previews name their mode.
ImpostorCamera GetImpostorBakeCamera( ImpostorBakeFrame frame ) {
    uint2 cell = uint2( preview.mMode % frame.mGrid, preview.mMode / frame.mGrid );
    return GetImpostorCamera( cell, frame.mGrid, frame.mUpperHalfOnly != 0 );
}
