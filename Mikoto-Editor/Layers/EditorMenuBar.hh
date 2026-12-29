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

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Layers/EditorContext.hh>

namespace mikoto::editor {
    /** The main menu. */
    class EditorMenuBar {
    public:
        explicit EditorMenuBar( EditorContext &context )
            : mContext{ context } {
        }

        auto DrawMainMenuBar() -> void;

        auto DrawFileMenu() -> void;

        /**
         * Discovers bundled project manifests and draws the Default Projects submenu.
         */
        auto DrawDefaultProjectsMenu() -> void;

        auto DrawEditMenu() -> void;

        /** Creates actors, as the Hierarchy's own menu does. */
        auto DrawActorMenu() -> void;

        /** What the Scene view shows. */
        auto DrawViewMenu() -> void;

        /** Draws physics debug options. */
        auto DrawPhysicsMenu() -> void;

        /** Selects the renderer image displayed in the Scene viewport. */
        auto DrawRenderOutputMenu() -> void;

        /** Shows and hides every panel. */
        auto DrawWindowMenu() -> void;

        auto DrawHelpMenu() -> void;

    private:
        /** The entries of the panels of a group, in the order they were registered in. */
        auto DrawPanels( eastl::string_view group ) -> void;

        /** The keys bound under a name, such as "Ctrl+S"; empty without any. */
        MKT_NODISCARD auto GetShortcut( core::cstr name ) const -> eastl::string;

    private:
        EditorContext &mContext;
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_MENU_BAR_HH
