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


#ifndef MIKOTO_UI_MARKDOWN_HH
#define MIKOTO_UI_MARKDOWN_HH

#include <filesystem>

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>

namespace mikoto::ui {

    /**
     * Turns Markdown into RML: CommonMark with tables. HTML in it shows as text. Headings get an id ( GetMarkdownId ), and the
     * dots and numbers of lists are elements of their own ( span.dot, span.number ), since RmlUi draws none.
     */
    MKT_NODISCARD auto MarkdownToRml( eastl::string_view markdown ) -> eastl::string;

    /** The id of a heading: its letters and digits in lower case, with dashes between words. */
    MKT_NODISCARD auto GetMarkdownId( eastl::string_view heading ) -> eastl::string;

    /** A file's translation beside it, such as README.es.md for README.md, or the file itself where there is none. */
    MKT_NODISCARD auto FindTranslation( const std::filesystem::path &file ) -> std::filesystem::path;
}// namespace mikoto::ui

#endif// MIKOTO_UI_MARKDOWN_HH
