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

#ifndef MIKOTO_EDITOR_APPLICATION_RENDERER_ROWS_HH
#define MIKOTO_EDITOR_APPLICATION_RENDERER_ROWS_HH

#include <imgui.h>

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {
    /** Opens the renderer panels' table: names on the left, controls on the right. End it with EndNumberTable. */
    MKT_NODISCARD auto BeginRendererRows( const char *id ) -> bool;

    /** Opens a table of names and numbers with a thin line between its rows. */
    MKT_NODISCARD auto BeginNumberTable( const char *id, int columns ) -> bool;
    auto EndNumberTable() -> void;

    /** The columns' names: the first at the left, the others at the right as the numbers below them. */
    auto DrawNumberTitles() -> void;

    /** Starts a row; the next control fills its right side. */
    auto RendererControlRow( const char *label ) -> void;

    /** A row with a value to read. */
    auto RendererMetricRow( const char *label, const char *value, const char *help = nullptr ) -> void;
    auto RendererMetricValue( const char *value ) -> void;

    /** A number with its thousands apart: 41,200. */
    MKT_NODISCARD auto FormatCount( core::u64 count ) -> eastl::string;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_RENDERER_ROWS_HH
