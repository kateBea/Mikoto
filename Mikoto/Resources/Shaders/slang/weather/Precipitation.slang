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

// Drops and flakes as the graphics card draws them ( WeatherModule ).

#pragma once

#include "base/Memory_Helpers.slang"

struct FallingDrop {
    float4 mTop;     // w: half its width in metres
    float4 mBottom;  // w: opacity
    float4 mRadiance;// w: 1 for a flake, 2 for a splash
};

struct Splash {
    float4 mPosition;// w: when it began
    float4 mNormal;
};

static const uint kDropArguments = 0;// vertices, instances, first vertex, first instance
static const float kSplashSeconds = 0.16;
