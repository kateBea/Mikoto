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

#include <EASTL/string_view.h>

namespace mikoto::editor::markdown {

    /**
     * @brief Draws Markdown as agents write it, wrapped to the space left on the line.
     *
     * Headings, paragraphs, bullet, numbered and task lists, block quotes, rules, tables and fenced
     * code, with inline **strong**, *emphasis*, `code` and [links]( url ). Anything else shows as written.
     */
    auto Draw( eastl::string_view text ) -> void;

    /** @brief Draws text as a code block: the code face on a rounded panel, with a copy button on hover. */
    auto DrawCode( eastl::string_view code ) -> void;
}// namespace mikoto::editor::markdown

#endif// MIKOTO_EDITOR_APPLICATION_MARKDOWN_VIEW_HH
