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

// A draw of the Game UI with its gradient in one constant buffer ( CompatibilityGameUiBinder ).

#pragma once

#include "../../../slang/base/GameUiDraw.slang"

struct GameUiParameters {
    GameUiDraw mDraw;
    GameUiGradient mGradient;
};

[[vk::binding( 0, 0 )]] ConstantBuffer<GameUiParameters> parameters : register( b0 );
