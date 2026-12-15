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

#ifndef MIKOTO_EDITOR_APPLICATION_EDITOR_FOLDERS_HH
#define MIKOTO_EDITOR_APPLICATION_EDITOR_FOLDERS_HH

#include <filesystem>
#include <string_view>

#include <Core/Core.hh>
#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** The bundled demo projects, relative to the editor's working folder. */
    inline constexpr std::string_view kDemoProjectsFolder{ "Resources/Demo Projects" };

    /**
     * @brief A file in the editor's preference folder, which roams with the user's settings.
     *
     * SDL's preference folder: %APPDATA%/Mikoto/Editor on Windows, ~/.local/share/Mikoto/Editor on Linux.
     * https://wiki.libsdl.org/SDL3/SDL_GetPrefPath
     *
     * @return The file's path, or empty when the folder is not available.
     */
    MKT_NODISCARD auto GetEditorPreferencePath( std::string_view file ) -> std::filesystem::path;

    /**
     * @brief The editor's cache: data it can rebuild, kept per user and never in a project.
     *
     * %LOCALAPPDATA%/Mikoto/Editor on Windows, ~/Library/Caches/Mikoto/Editor on macOS and
     * $XDG_CACHE_HOME/Mikoto/Editor ( ~/.cache by default ) elsewhere; the temporary folder when none is set.
     * https://specifications.freedesktop.org/basedir-spec/latest/
     *
     * @return The folder, which may not exist yet.
     */
    MKT_NODISCARD auto GetEditorCacheFolder() -> std::filesystem::path;

    /** @return Whether path is inside folder, both made absolute; a folder is not inside itself. */
    MKT_NODISCARD auto IsInsideFolder( const std::filesystem::path &path, const std::filesystem::path &folder ) -> bool;

    /** @return Whether the project file is one of the bundled demos. */
    MKT_NODISCARD auto IsDemoProject( const filesystem::Path &projectFile ) -> bool;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_EDITOR_FOLDERS_HH
