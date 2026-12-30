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

#ifndef MIKOTO_EDITOR_APPLICATION_TREE_ROW_HH
#define MIKOTO_EDITOR_APPLICATION_TREE_ROW_HH

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /** One line of a list whose lines lie in each other. */
    struct TreeRow {
        ImVec2 mOrigin{}; /**< on the desktop */
        core::f32 mHeight{};
        core::u32 mDepth{};

        bool mHasChildren{};
        bool mIsClosed{};

        core::cstr mIcon{};
        ImU32 mColor{};
    };

    /** What DrawTreeRow leaves to its caller. */
    struct TreeRowResult {
        bool mIsArrowPressed{};
        ImVec2 mText{}; /**< where the name begins */
    };

    /** Draws the arrow and the icon over a line that is already there, such as a Selectable that allows overlap. */
    MKT_NODISCARD auto DrawTreeRow( const TreeRow &row ) -> TreeRowResult;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TREE_ROW_HH
