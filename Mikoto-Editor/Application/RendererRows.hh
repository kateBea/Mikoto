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

#include <Core/Core.hh>

namespace mikoto::editor {
    /** Opens the renderer panels' table: names on the left, controls on the right. End it with ImGui::EndTable. */
    MKT_NODISCARD auto BeginRendererRows( const char *id, ImGuiTableFlags flags = ImGuiTableFlags_None ) -> bool;

    /** Starts a row; the next control fills its right side. */
    auto RendererControlRow( const char *label ) -> void;

    /** A row with a value to read. */
    auto RendererMetricRow( const char *label, const char *value ) -> void;
    auto RendererMetricValue( const char *value ) -> void;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_RENDERER_ROWS_HH
