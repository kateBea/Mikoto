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

// The editor's themes in the interface: the list in Preferences > Appearance, and a window of its
// own that edits the colours and sizes of the theme in use. Changes show on the whole editor at
// once; the first one to a theme that ships with the editor goes to a copy.

#ifndef MIKOTO_EDITOR_THEME_EDITOR_HH
#define MIKOTO_EDITOR_THEME_EDITOR_HH

#include <EASTL/string.h>

#include <imgui.h>

#include <Application/ThemeLibrary.hh>

namespace mikoto::editor {

    /** The window that edits a theme's colors and sizes. */
    class ThemeEditor final {
    public:
        /** What happened to the theme in use. */
        struct Result {
            bool mChanged{}; /**< it looks different, or is another one */
            bool mWantsSave{};
        };

        explicit ThemeEditor( const filesystem::Path &userDirectory );

        /** Writes the theme called @p name, when it has changes. Throws when it cannot. */
        auto Save( eastl::string_view name ) -> void;

        /** The list and its actions, for Preferences.
         * @param active The name of the theme in use, changed by choosing another.
         * @return Whether the theme in use looks different now.
         */
        MKT_NODISCARD auto DrawSelector( eastl::string &active ) -> bool;

        /** The window that edits the theme in use, while it is open. */
        MKT_NODISCARD auto DrawWindow( eastl::string &active ) -> Result;

        /** The theme called @p name, or the default one when it is gone. */
        MKT_NODISCARD auto Resolve( eastl::string_view name ) const -> const imgui::Theme &;

    private:
        // [Internal usage]
        auto DrawName( core::usize index, eastl::string &active ) -> bool;

        MKT_NODISCARD auto DrawActions( core::usize index, eastl::string &active ) -> bool;
        MKT_NODISCARD auto DrawSizes( imgui::Theme &theme ) const -> bool;
        MKT_NODISCARD auto DrawEditorColors( imgui::Theme &theme, const imgui::Theme &saved ) const -> bool;
        MKT_NODISCARD auto DrawInterfaceColors( imgui::Theme &theme, const imgui::Theme &saved ) const -> bool;

    private:
        ThemeLibrary mLibrary;
        ImGuiTextFilter mFilter{};
        eastl::string mStatus{};

        // The name while it is typed; the theme takes it when the field is left.
        eastl::string mName{};

        bool mIsOpen{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_THEME_EDITOR_HH
