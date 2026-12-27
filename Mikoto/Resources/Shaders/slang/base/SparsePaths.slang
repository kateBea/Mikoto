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


// Less than one path per pixel: some pixels go without one in each frame, others in the next, and take the light of
// those beside them ( SparsePathsFill_Comp ).

#pragma once

static const uint kSparseNone = 0;
static const uint kSparseThreeQuarters = 1;// one pixel of each square of four goes without
static const uint kSparseHalf = 2;         // every other one, like a chessboard

// The turns of a square's four pixels, far from the last one each time.
static const uint kSparseTurns[4] = { 0, 3, 1, 2 };

// What stands in the noisy picture's alpha until the gaps are filled.
static const float kSparseGap = 0.0;
static const float kSparseOwnLight = 2.0;// it glows, or its light is of another kind: nothing for its neighbors

/** Whether it is this pixel's turn to go without. None of the pixels a gap borrows from have theirs in the same frame. */
bool IsSparseTurn( uint pattern, uint2 pixel, uint frame ) {
    if ( pattern == kSparseHalf ) {
        return ( ( pixel.x + pixel.y + frame ) & 1u ) != 0;
    }

    return pattern == kSparseThreeQuarters && ( pixel.x & 1u ) + ( pixel.y & 1u ) * 2u == kSparseTurns[frame & 3u];
}
