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

#ifndef MIKOTO_EDITOR_APPLICATION_CHOICE_CARDS_HH
#define MIKOTO_EDITOR_APPLICATION_CHOICE_CARDS_HH

#include <EASTL/functional.h>
#include <EASTL/span.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /** One of a few choices that a picture tells apart faster than a word. */
    struct ChoiceCard {
        /** Draws the picture into a rectangle on the screen. */
        using DrawPicture = eastl::function<void( ImDrawList &draw, const ImVec2 &minimum, const ImVec2 &maximum )>;

        core::cstr mName{};
        core::cstr mNote{}; /**< a second, quiet line */
        core::cstr mHelp{}; /**< shows on hover */
        DrawPicture mPicture{};
    };

    /** Where the cards have their pictures, in font sizes. */
    struct ChoiceCardLayout {
        core::f32 mPictureSize{ 3.2f }; /**< its height over the name, its width beside it */
        bool mIsBeside{};
        core::u32 mColumns{}; /**< as many cards in a row; zero puts all of them in one */
    };

    /**
     * Choices side by side as cards, across the window. The picked one has an outline.
     * @param[in,out] selected The place of the picked one.
     * @returns True when one was pressed, be it the one that was picked before.
     */
    auto DrawChoiceCards( core::cstr id, eastl::span<const ChoiceCard> cards, const ChoiceCardLayout &layout, core::usize &selected ) -> bool;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_CHOICE_CARDS_HH
