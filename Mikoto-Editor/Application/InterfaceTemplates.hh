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

#ifndef MIKOTO_EDITOR_INTERFACE_TEMPLATES_HH
#define MIKOTO_EDITOR_INTERFACE_TEMPLATES_HH

#include <Core/Core.hh>

namespace mikoto::scene {
    class Actor;
}

namespace mikoto::editor {
    struct EditorState;

    /**
     * Adds a finished menu where players change the keys of the project's input actions: a canvas, which can be changed
     * like any other, and the script ControlsMenu.luau in the project, which is kept if it is already there.
     * @return Null when the scene doesn't take it.
     * @throws std::runtime_error When the script can't be written.
     */
    auto CreateControlsMenu( EditorState &state, scene::Actor *parent ) -> scene::Actor *;

    /**
     * Adds a round map in the corner of the screen: a canvas with an image, and below it a camera that looks down on
     * whom the script MapCamera.luau in the project follows.
     * @return Null when the scene doesn't take it.
     * @throws std::runtime_error When the script can't be written.
     */
    auto CreateCornerMap( EditorState &state, scene::Actor *parent ) -> scene::Actor *;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_INTERFACE_TEMPLATES_HH
