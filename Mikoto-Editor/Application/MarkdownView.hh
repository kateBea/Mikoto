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

#ifndef MIKOTO_EDITOR_APPLICATION_MARKDOWN_VIEW_HH
#define MIKOTO_EDITOR_APPLICATION_MARKDOWN_VIEW_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/string_view.h>

#include <Core/Types.hh>

namespace mikoto::editor::markdown {

    /** What a name written as `code` stands for, when the editor can open it. */
    struct Target {
        core::cstr mIcon{};
        eastl::function<void()> mOpen{};
    };

    /** Looks a name up; nothing when it is only a word. It is asked again every frame. */
    using TargetFinder = eastl::function<eastl::optional<Target>( eastl::string_view name )>;

    /**
     * Draws Markdown as agents write it, wrapped to the space left on the line.
     *
     * Headings, paragraphs, bullet, numbered and task lists, block quotes, rules, tables and fenced
     * code, with inline **strong**, *emphasis*, `code` and [links]( url ). Anything else shows as written.
     *
     * @param finder Makes buttons of the names it knows.
     */
    auto Draw( eastl::string_view text, const TargetFinder &finder = {} ) -> void;

    /** Draws text as a code block: the code face on a rounded panel, with a copy button. */
    auto DrawCode( eastl::string_view code, eastl::string_view language = {} ) -> void;
}// namespace mikoto::editor::markdown

#endif// MIKOTO_EDITOR_APPLICATION_MARKDOWN_VIEW_HH
