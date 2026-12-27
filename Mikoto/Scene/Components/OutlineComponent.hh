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

#ifndef MIKOTO_SCENE_COMPONENTS_OUTLINE_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_OUTLINE_COMPONENT_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    /**
     * Draws an outline around the actor and the actors below it: a pickup, a target, the unit
     * under the cursor. It shows through what stands in front, unless mBehindObjects says
     * otherwise. Actors with the same group number get one outline around all of them; different
     * numbers are outlined separately, the higher one on top where they touch.
     */
    struct OutlineComponent {
        static constexpr core::f32 kMinWidth{ 1.0f };
        static constexpr core::f32 kMaxWidth{ 64.0f };

        core::float4 mColor{ 1.0f, 0.85f, 0.2f, 1.0f };
        core::f32 mWidth{ 4.0f }; /**< pixels of the rendered image */
        core::f32 mFade{};        /**< how much of the opacity is gone where the line ends: 0 keeps it sharp */
        core::f32 mBehindObjects{ 1.0f }; /**< opacity where something is in front: 0 hides the line there */
        core::u32 mGroup{};
        bool mEnabled{ true };

        auto operator==( const OutlineComponent &other ) const -> bool = default;

        /** Keeps the colour, the fade and the opacity within 0 to 1 and the width within its range. */
        auto Sanitize() -> void;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_OUTLINE_COMPONENT_HH
