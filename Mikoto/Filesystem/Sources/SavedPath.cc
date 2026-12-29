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

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/SavedPath.hh>

namespace mikoto::filesystem {

    // The engine's resources, in the application's folder, and the editor's own files inside them.
    static constexpr std::string_view kResourcesFolder{ "Resources" };
    static constexpr std::string_view kEditorFolder{ "Editor" };

    static auto ToText( const std::filesystem::path &path ) -> std::string {
        const auto text{ path.generic_u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    static auto IsInside( const std::filesystem::path &path, const std::filesystem::path &folder ) -> bool {
        const auto relative{ path.lexically_relative( folder ) };
        return !relative.empty() && *relative.begin() != "..";
    }

    // Projects are moved together with what lies beside them at most.
    static auto StaysBehind( const std::filesystem::path &file, const std::filesystem::path &folder ) -> bool {
        const auto root{ CacheDirectories::GetRoots().mProject };

        if ( root.IsEmpty() ) {
            return false;
        }

        const auto project{ root.GetPathTyped<std::filesystem::path>() };
        return IsInside( folder, project ) && !IsInside( file, project.parent_path() );
    }

    auto MakeEnginePath( const std::filesystem::path &path ) -> std::string {
        const auto file{ std::filesystem::absolute( path ).lexically_normal() };
        const auto inside{ file.lexically_relative( std::filesystem::absolute( kResourcesFolder ) ) };

        if ( inside.empty() || *inside.begin() == ".." || *inside.begin() == kEditorFolder ) {
            return {};
        }

        return std::string{ kEnginePathPrefix } + ToText( inside );
    }

    auto MakeSavedPath( const std::filesystem::path &path, const std::filesystem::path &directory ) -> std::string {
        if ( auto engine{ MakeEnginePath( path ) }; !engine.empty() ) {
            return engine;
        }

        const auto file{ std::filesystem::absolute( path ).lexically_normal() };
        const auto folder{ directory.empty() ? directory : std::filesystem::absolute( directory ).lexically_normal() };
        const auto relative{ file.lexically_relative( folder ) };
        return ToText( relative.empty() || StaysBehind( file, folder ) ? file : relative );
    }

    auto ResolveSavedPath( std::string_view text, const std::filesystem::path &directory ) -> std::filesystem::path {
        if ( text.empty() ) {
            return {};
        }

        if ( text.starts_with( kEnginePathPrefix ) ) {
            const auto inside{ std::filesystem::u8path( text.substr( kEnginePathPrefix.size() ) ) };
            return ( std::filesystem::absolute( kResourcesFolder ) / inside ).lexically_normal();
        }

        // Joining an absolute path replaces the folder.
        return ( directory / std::filesystem::u8path( text ) ).lexically_normal();
    }
}// namespace mikoto::filesystem
