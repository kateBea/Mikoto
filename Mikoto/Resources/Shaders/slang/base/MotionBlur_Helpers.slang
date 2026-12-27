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

// Motion blur in a picture, after McGuire, Hennessy, Bukowski and Osman, "A Reconstruction Filter for
// Plausible Motion Blur", I3D 2012 ( renderer/MotionBlurModule ).
// https://casual-effects.com/research/McGuire2012Blur/
//
// A pixel shows what crossed it while the shutter was open. The picture is read along the fastest motion
// nearby, and each sample counts by whether it, or the pixel itself, moved far enough to cover the other.

#pragma once

// A tile's side, in pixels, and the longest way from a streak's middle to its end: the tiles around a
// pixel then hold everything that can reach it. Mirrored in MotionBlurModule.cc.
static const int kMotionBlurTile = 32;
static const float kMotionBlurReach = 32.0;

// Shorter than this it can't be seen.
static const float kSmallestMotion = 0.5;

/** Half the way that something moves while the shutter is open, in pixels. */
float2 GetStreak( float2 motion, float2 size, float shutter ) {
    float2 streak = 0.5 * shutter * motion * size;
    float length = length( streak );
    return streak * min( 1.0, kMotionBlurReach / max( length, 1e-6 ) );
}
