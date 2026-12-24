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

#include "base/CompatibilityImGui.slang"

struct Input {
    [[vk::location( 0 )]] float2 mPosition : POSITION;
    [[vk::location( 1 )]] float2 mUv : TEXCOORD0;
    [[vk::location( 2 )]] float4 mColor : COLOR;
};

[shader( "vertex" )]
ImGuiVaryings main( Input input ) {
    ImGuiVaryings output;
    output.mPosition = float4( input.mPosition * parameters.mScale + parameters.mTranslation, 0.0, 1.0 );
    output.mColor = input.mColor;
    output.mUv = input.mUv;
    return output;
}
