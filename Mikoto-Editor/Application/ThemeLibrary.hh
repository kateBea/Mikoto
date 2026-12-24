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

// The editor's themes: the ones it ships ( EditorPaths::mThemes ) and the user's own, each a .mkttheme
// file ( TOML: a name, Dear ImGui's colours and sizes, and the editor's colours ).

#ifndef MIKOTO_EDITOR_THEME_LIBRARY_HH
#define MIKOTO_EDITOR_THEME_LIBRARY_HH

#include <EASTL/optional.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <ImGui/Theme.hh>

namespace mikoto::editor {

    /** The themes that come with the editor and the user's own. */
    class ThemeLibrary final {
    public:
        /** A theme, its file and whether it has changes that aren't saved. */
        struct Entry {
            imgui::Theme mTheme{};
            imgui::Theme mSaved{}; /**< what Revert goes back to */
            filesystem::Path mFile{};
            bool mBuiltIn{}; /**< ships with the editor and is not written to */
            bool mUnsaved{};
        };

        /** @param userDirectory Where the user's themes are; made when the first one is saved. */
        explicit ThemeLibrary( const filesystem::Path &userDirectory );

        /** Writes a user theme to its file, which follows the theme's name. Throws when it cannot. */
        auto Save( core::usize index ) -> void;
        auto Remove( core::usize index ) -> void;

        /** Shows @p theme in place of a user theme, under the name it has; Save writes it. */
        auto Edit( core::usize index, const imgui::Theme &theme ) -> void;

        /** Renames a user theme, unless another one has the name. */
        auto Rename( core::usize index, eastl::string_view name ) -> bool;

        /** Takes back the colours and sizes changed since the last save. */
        auto Revert( core::usize index ) -> void;

        /** Writes any theme to @p file, for another machine or person. */
        auto Export( core::usize index, const filesystem::Path &file ) const -> void;

        /** Copies the theme in @p file to the user's; its index. Throws when it is not a theme. */
        auto Import( const filesystem::Path &file ) -> core::usize;

        /** A user copy of a theme under a free name, not saved yet; its index. */
        auto Duplicate( core::usize index ) -> core::usize;

        MKT_NODISCARD auto GetEntries() const -> const eastl::vector<Entry> &;
        MKT_NODISCARD auto Find( eastl::string_view name ) const -> eastl::optional<core::usize>;

        /** The theme called @p name, or the default one when it is gone. */
        MKT_NODISCARD auto Resolve( eastl::string_view name ) const -> const imgui::Theme &;

    private:
        // [Internal usage]
        auto LoadFolder( const filesystem::Path &directory, bool builtIn ) -> void;

        /** @p name, or with a number after it when another theme has it. */
        MKT_NODISCARD auto MakeFreeName( eastl::string_view name ) const -> eastl::string;

    private:
        filesystem::Path mUserDirectory{};
        eastl::vector<Entry> mEntries{};// never empty: the default theme comes first
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_THEME_LIBRARY_HH
