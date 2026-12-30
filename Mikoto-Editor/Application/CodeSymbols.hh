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

#ifndef MIKOTO_EDITOR_APPLICATION_CODE_SYMBOLS_HH
#define MIKOTO_EDITOR_APPLICATION_CODE_SYMBOLS_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <glm/common.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <ImGui/TextEditor.hh>

namespace mikoto::editor {

    /** A function or type of a source file. */
    struct CodeSymbol {
        eastl::string mName{};
        core::i32 mLine{}; /**< from 0 */
    };

    /** The functions and types of @p text, found by its lines and not by a parser: enough to jump to them. */
    MKT_NODISCARD auto FindCodeSymbols( eastl::string_view text, imgui::TextLanguage language ) -> eastl::vector<CodeSymbol>;

    /** Without the spaces, tabs and carriage returns around it. */
    MKT_NODISCARD auto TrimSpaces( eastl::string_view text ) -> eastl::string_view;

    /** Calls @p visit with each line of @p text and its number, from 0. */
    template<typename Visitor>
    auto ForEachLine( const eastl::string_view text, Visitor &&visit ) -> void {
        core::i32 number{};
        core::usize begin{};

        while ( begin <= text.size() ) {
            const auto end{ glm::min( text.find( '\n', begin ), text.size() ) };
            visit( text.substr( begin, end - begin ), number );

            begin = end + 1;
            ++number;
        }
    }

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_CODE_SYMBOLS_HH
