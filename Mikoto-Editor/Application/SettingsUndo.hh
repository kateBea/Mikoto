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

#ifndef MIKOTO_APPLICATION_SETTINGS_UNDO_HH
#define MIKOTO_APPLICATION_SETTINGS_UNDO_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>

#include <Core/Core.hh>

namespace mikoto::editor {
    struct EditorState;

    /**
     * The editor camera, the style of the Scene view and the renderer settings, which the project
     * saves, as text.
     *
     * The Settings and Renderer panels edit them; both record into the project-settings
     * document. The camera's pose is left out, so undo never moves the view.
     */
    MKT_NODISCARD auto CaptureProjectSettings( const EditorState &state ) -> eastl::optional<eastl::string>;

    /** Applies such a text. Renderer settings that aren't in it return to their defaults. */
    auto ApplyProjectSettings( EditorState &state, const eastl::string &text ) -> void;

    /** Records one finished edit of those settings. */
    auto RecordProjectSettings( EditorState &state, eastl::string before, eastl::string after ) -> void;
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_SETTINGS_UNDO_HH
