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

#ifndef MIKOTO_TEXT_TEXT_STYLE_HH
#define MIKOTO_TEXT_TEXT_STYLE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::text {

    /** How letters look. Lengths are in ems, so they grow with the text; an effect with zero alpha is off. */
    struct TextStyle {
        core::float4 mColor{ 1.0f };

        // A line around each letter, outside its shape.
        core::float4 mOutlineColor{ 0.0f, 0.0f, 0.0f, 1.0f };
        core::f32 mOutlineWidth{};

        /** The letters again behind the text, moved ( x right, y down ) and blurred. */
        core::float4 mShadowColor{ 0.0f, 0.0f, 0.0f, 0.0f };
        core::float2 mShadowOffset{ 0.04f, 0.04f };
        core::f32 mShadowBlur{ 0.05f };

        // Light around the letters.
        core::float4 mGlowColor{ 1.0f, 1.0f, 1.0f, 0.0f };
        core::f32 mGlowRadius{ 0.2f };

        auto operator==( const TextStyle & ) const -> bool = default;
    };

    inline constexpr core::f32 kMaxOutlineWidth{ 0.125f };
    inline constexpr core::f32 kMaxShadowOffset{ 0.5f };
    inline constexpr core::f32 kMaxShadowBlur{ 0.25f };
    inline constexpr core::f32 kMaxGlowRadius{ 0.5f };
}// namespace mikoto::text

#endif// MIKOTO_TEXT_TEXT_STYLE_HH
