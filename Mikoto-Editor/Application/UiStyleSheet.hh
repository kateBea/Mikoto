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

#ifndef MIKOTO_APPLICATION_UI_STYLE_SHEET_HH
#define MIKOTO_APPLICATION_UI_STYLE_SHEET_HH

#include <EASTL/string.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** What a style sheet for game interfaces ( .rcss ) holds, as far as a preview needs it. */
    struct UiStyleSheet {
        eastl::vector<eastl::string> mSelectors{}; /**< of single elements, without states: button.secondary */
        eastl::vector<eastl::string> mColors{};    /**< as they are written */
    };

    /** A page that shows the controls a style sheet is for, and those of them that stand for a state such as "hover". */
    struct UiControlPage {
        eastl::string mRml{};
        eastl::vector<eastl::pair<eastl::string, core::cstr>> mStates{}; /**< the element's id, and the state */
    };

    /** Empty when the file can't be read. */
    MKT_NODISCARD auto ReadUiStyleSheet( const filesystem::Path &file ) -> UiStyleSheet;

    /** @return No text when the sheet is for none of the controls, but only for the parts of some page. */
    MKT_NODISCARD auto MakeUiControlPage( const UiStyleSheet &sheet, const filesystem::Path &file ) -> UiControlPage;

    /** The pages ( .rml ) in the folders that use a style sheet, by name. */
    MKT_NODISCARD auto FindUiPages( const filesystem::Path &sheet, const eastl::vector<filesystem::Path> &folders ) -> eastl::vector<filesystem::Path>;
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_UI_STYLE_SHEET_HH
