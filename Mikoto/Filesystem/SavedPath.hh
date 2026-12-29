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

#ifndef MIKOTO_FILESYSTEM_SAVED_PATH_HH
#define MIKOTO_FILESYSTEM_SAVED_PATH_HH

#include <filesystem>
#include <string>
#include <string_view>

#include <Core/Core.hh>

namespace mikoto::filesystem {

    /**
     * How files name other files. A scene, a material or a font names them relative to itself, so
     * a project folder can move. The engine's own resources are beside every application, so they
     * are named from its Resources folder instead: "engine:/Shapes/cube/scene.gltf".
     */
    inline constexpr std::string_view kEnginePathPrefix{ "engine:/" };

    /**
     * The text naming a file in another one, in UTF-8 with forward slashes.
     *
     * @param path The file to name.
     * @param directory The folder of the file that names it; empty when it has none yet.
     * @return "engine:/..." for one of the engine's resources, else the path from @p directory.
     * A file on another drive has no such path and keeps its absolute one, and so does a file that is neither
     * in the open project nor in the folder beside it: it stays where it is when the project moves.
     */
    MKT_NODISCARD auto MakeSavedPath( const std::filesystem::path &path, const std::filesystem::path &directory ) -> std::string;

    /** "engine:/..." for one of the engine's resources; empty for any other file. */
    MKT_NODISCARD auto MakeEnginePath( const std::filesystem::path &path ) -> std::string;

    /** The file that a text made by MakeSavedPath names; empty text names none. */
    MKT_NODISCARD auto ResolveSavedPath( std::string_view text, const std::filesystem::path &directory ) -> std::filesystem::path;
}// namespace mikoto::filesystem

#endif// MIKOTO_FILESYSTEM_SAVED_PATH_HH
