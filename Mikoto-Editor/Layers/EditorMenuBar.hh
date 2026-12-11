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

#ifndef MIKOTO_LAYERS_EDITOR_MENU_BAR_HH
#define MIKOTO_LAYERS_EDITOR_MENU_BAR_HH

#include <Layers/EditorContext.hh>

namespace mikoto::editor {
    class EditorMenuBar {
    public:
        explicit EditorMenuBar( EditorContext &context )
            : mContext{ context } {
        }

        auto DrawMainMenuBar() -> void;

        auto DrawFileMenu() -> void;

        // Docking, menus and editor chrome.
        /**
         * @brief Discovers bundled project manifests and draws the Default Projects submenu.
         */
        auto DrawDefaultProjectsMenu() -> void;

        auto DrawEditMenu() -> void;

        auto DrawGameObjectMenu() -> void;

        auto DrawWindowMenu() -> void;

        auto DrawToolsMenu() -> void;

        /**
         * @brief Draws physics debug options and simulation settings.
         */
        auto DrawPhysicsMenu() -> void;

        /**
         * @brief Draws audio mixer and profiler commands.
         */
        auto DrawAudioMenu() -> void;

        /**
         * @brief Draws renderer diagnostics, overlays and output selection.
         */
        auto DrawGraphicsMenu() -> void;

        /**
         * @brief Selects the renderer image displayed in the Scene viewport.
         */
        auto DrawRenderOutputMenu() -> void;

        auto DrawPlatformMenu() -> void;

        auto DrawHelpMenu() -> void;

    private:
        EditorContext &mContext;

    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_MENU_BAR_HH
