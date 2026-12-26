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

// The editor's interface where textures are bound one by one. Letters come from ImGui's own atlas.

#pragma once

// Matches CompatibilityImGuiConstants.
struct CompatibilityImGuiParameters {
    float2 mScale;          // from the window's points to clip space
    float2 mTranslation;
    uint mChannels;         // ImageChannels
    uint mEncoding;         // ImageEncoding
    uint2 mPadding;
};

[[vk::binding( 0, 0 )]] ConstantBuffer<CompatibilityImGuiParameters> parameters : register( b0 );

struct ImGuiVaryings {
    float4 mPosition : SV_Position;
    [[vk::location( 0 )]] float4 mColor : COLOR0;
    [[vk::location( 1 )]] float2 mUv : TEXCOORD0;
};
