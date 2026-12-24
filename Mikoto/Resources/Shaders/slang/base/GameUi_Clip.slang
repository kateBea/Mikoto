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

// The UI's clip mask, in the image's own pixels: RmlUi's rounded and transformed clip shapes.

#pragma once

// The clip mask holds how many of its shapes cover a pixel, one step of its eight bits each.
static const float kGameUiClipSteps = 255.0;

// Whether a pixel of the image shows under a clip mask at this level.
bool IsInsideGameUiClip( Texture2D mask, uint level, float2 pixel ) {
    return level == 0 || uint( mask.Load( int3( int2( pixel ), 0 ) ).r * kGameUiClipSteps + 0.5 ) >= level;
}
