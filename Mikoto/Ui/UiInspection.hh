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

#ifndef MIKOTO_UI_UI_INSPECTION_HH
#define MIKOTO_UI_UI_INSPECTION_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Ui/UiDocument.hh>

namespace mikoto::ui {

    /** An element of an open document, as its file has it. */
    struct UiElementInfo {
        Rml::Element *mElement{}; /**< only until the document changes */
        eastl::string mPath{};    /**< the same one after a reload, unless elements before it came or went */
        eastl::string mName{};    /**< button#play.wide */
        eastl::string mTitle{};   /**< the shortest name it has: play */
        eastl::string mKind{};    /**< button, or for an input what it is: input.range */
        eastl::string mText{};    /**< what it says itself */
        core::u32 mDepth{};
    };

    /** The styles that one rule of a style sheet gives an element. */
    struct UiStyleRule {
        // Empty for styles on the element itself.
        eastl::string mSelector{};
        eastl::string mFile{};
        core::u32 mLine{};

        eastl::vector<eastl::pair<eastl::string, eastl::string>> mProperties{};
    };

    /** All elements from the body on, each before those in it. */
    MKT_NODISCARD auto CollectElements( const UiDocument &document ) -> eastl::vector<UiElementInfo>;

    /** The rules an element's own styles come from, the strongest first. Styles that a stronger rule replaced are left out. */
    MKT_NODISCARD auto CollectStyles( Rml::Element &element ) -> eastl::vector<UiStyleRule>;

    /** Where an element is, with its border: x, y, width and height in the target's pixels. */
    MKT_NODISCARD auto GetElementBox( Rml::Element &element ) -> core::float4;

    /** The element of the document at a point of its target, in pixels. Null for none. */
    MKT_NODISCARD auto FindElementAt( const UiDocument &document, core::float2 point ) -> Rml::Element *;

    /** Shows an element as if it were in a state such as "hover", whatever the pointer does. */
    auto ShowState( const UiDocument &document, eastl::string_view id, eastl::string_view state ) -> void;

}// namespace mikoto::ui

#endif// MIKOTO_UI_UI_INSPECTION_HH
