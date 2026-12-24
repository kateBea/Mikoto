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

#include <string>
#include <system_error>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <Application/EditorFolders.hh>
#include <Application/EditorPaths.hh>

namespace mikoto::editor {

    static constexpr const char *kOrganization{ "Mikoto" };
    static constexpr const char *kApplication{ "Editor" };

    auto GetEditorPreferencePath( std::string_view file ) -> std::filesystem::path {
        char *folder{ SDL_GetPrefPath( kOrganization, kApplication ) };

        if ( folder == nullptr ) {
            return {};
        }

        // SDL gives UTF-8.
        const std::filesystem::path path{ std::u8string{ reinterpret_cast<const char8_t *>( folder ) } };
        SDL_free( folder );
        return path / std::filesystem::path{ std::u8string{ reinterpret_cast<const char8_t *>( file.data() ), file.size() } };
    }

    auto IsInsideFolder( const std::filesystem::path &path, const std::filesystem::path &folder ) -> bool {
        if ( path.empty() || folder.empty() ) {
            return false;
        }

        std::error_code error{};
        const auto relative{ std::filesystem::weakly_canonical( path, error ).lexically_relative( std::filesystem::weakly_canonical( folder, error ) ) };
        return !relative.empty() && !relative.is_absolute() && *relative.begin() != ".." && relative != ".";
    }

    auto IsDemoProject( const filesystem::Path &projectFile ) -> bool {
        return !projectFile.IsEmpty() && IsInsideFolder( projectFile.GetPathTyped<std::filesystem::path>(), GetEditorPaths().mDemos );
    }
}// namespace mikoto::editor
