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

#ifndef MIKOTO_EDITOR_APPLICATION_PAGE_LIST_HH
#define MIKOTO_EDITOR_APPLICATION_PAGE_LIST_HH

#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /** A page in the list beside it. */
    struct PageListEntry {
        core::cstr mNameKey{};
        core::cstr mIcon{};
        eastl::string_view mNote{}; /**< a quiet word at the right end, if there is room */
        bool mIsMarked{};           /**< a dot at the right end */
    };

    // The list of a window with pages. Its rows reach from edge to edge, so draw it in a strip without padding at the sides.

    /** A quiet title over the pages that follow. */
    auto DrawPageListGroup( core::cstr nameKey ) -> void;

    /** @return Whether it was picked. */
    auto DrawPageListEntry( const PageListEntry &entry, bool isSelected ) -> bool;

    /**
     * The name of a page in large letters, and a line on what it is for.
     * @param reserved Room to leave at the right end for a button.
     */
    auto DrawPageTitle( core::cstr nameKey, core::cstr aboutKey, core::f32 reserved = 0.0f ) -> void;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_PAGE_LIST_HH
