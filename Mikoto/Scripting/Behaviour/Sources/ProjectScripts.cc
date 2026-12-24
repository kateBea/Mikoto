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


#include <filesystem>
#include <system_error>

#include <Filesystem/SavedPath.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

namespace mikoto::scripting {

    static constexpr const char *kCSharpFolder{ "Scripts/CSharp" };
    static constexpr const char *kNativeFolder{ "Scripts/Cpp" };
    static constexpr const char *kLuaFolder{ "Scripts/Lua" };
    static constexpr const char *kCSharpProjectName{ "Mikoto.Scripts.csproj" };
    static constexpr const char *kCSharpProjectExtension{ ".csproj" };
    // Inside the project's cache ( filesystem::CacheKind::eScripts ).
    static constexpr const char *kCSharpBuildFolder{ "Scripts/CSharp" };
    static constexpr const char *kNativeBuildFolder{ "Scripts/Native" };
    static constexpr const char *kLuaTypesFile{ "Scripts/Lua/mikoto.d.luau" };
    static constexpr const char *kNativeModuleName{ "MikotoScripts.mktnative" };
    static constexpr const char *kAssemblyExtension{ ".dll" };

    // The engine thread sets these when a project opens; scripts read them there.
    struct ProjectFolders {
        filesystem::Path mDirectory{};
        filesystem::Path mAssets{};
        filesystem::Path mCache{};
        bool mEditor{};
    };

    static auto GetFolders() -> ProjectFolders & {
        static ProjectFolders folders{};
        return folders;
    }

    static auto Native( const filesystem::Path &path ) -> std::filesystem::path {
        return path.GetPathTyped<std::filesystem::path>();
    }

    auto ProjectScripts::SetProject( const filesystem::Path &directory, const filesystem::Path &assets, const filesystem::Path &cache ) -> void {
        auto &folders{ GetFolders() };
        folders.mDirectory = directory.ToAbsolute();
        folders.mAssets = assets.ToAbsolute();
        folders.mCache = cache.ToAbsolute();
    }

    auto ProjectScripts::SetEditor( bool editor ) -> void {
        GetFolders().mEditor = editor;
    }

    auto ProjectScripts::IsEditor() -> bool {
        return GetFolders().mEditor;
    }

    auto ProjectScripts::GetDirectory() -> const filesystem::Path & {
        return GetFolders().mDirectory;
    }

    auto ProjectScripts::GetAssetsDirectory() -> const filesystem::Path & {
        return GetFolders().mAssets;
    }

    auto ProjectScripts::GetCacheDirectory() -> const filesystem::Path & {
        return GetFolders().mCache;
    }

    auto ProjectScripts::Resolve( eastl::string_view path ) -> filesystem::Path {
        return filesystem::Path{ filesystem::ResolveSavedPath( { path.data(), path.size() }, Native( GetDirectory() ) ) };
    }

    auto ProjectScripts::Resolve( const filesystem::Path &path ) -> filesystem::Path {
        return Resolve( path.GetPath() );
    }

    auto ProjectScripts::Resolve( core::cstr path ) -> filesystem::Path {
        return Resolve( eastl::string_view{ path } );
    }

    // A relative path already is the project's.
    auto ProjectScripts::MakeRelative( const filesystem::Path &path ) -> eastl::string {
        if ( path.IsEmpty() ) {
            return {};
        }

        const auto absolute{ std::filesystem::absolute( Native( Resolve( path ) ) ).lexically_normal() };
        const auto relative{ GetDirectory().IsEmpty() ? std::filesystem::path{} : absolute.lexically_relative( Native( GetDirectory() ) ) };
        const bool inside{ !relative.empty() && *relative.begin() != ".." };

        if ( !inside ) {
            if ( const auto engine{ filesystem::MakeEnginePath( absolute ) }; !engine.empty() ) {
                return engine.c_str();
            }
        }

        const auto text{ ( inside ? relative : absolute ).generic_u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    auto ProjectScripts::GetCSharpProject() -> filesystem::Path {
        const auto folder{ Native( GetAssetsDirectory() ) / kCSharpFolder };
        std::error_code error{};

        for ( const auto &entry: std::filesystem::directory_iterator{ folder, error } ) {
            if ( entry.is_regular_file() && entry.path().extension() == kCSharpProjectExtension ) {
                return filesystem::Path{ entry.path() };
            }
        }

        return filesystem::Path{ folder / kCSharpProjectName };
    }

    auto ProjectScripts::GetCSharpAssembly( const filesystem::Path &project ) -> filesystem::Path {
        const auto name{ Native( project ).stem().string() + kAssemblyExtension };
        return filesystem::Path{ Native( GetCacheDirectory() ) / kCSharpBuildFolder / name };
    }

    auto ProjectScripts::GetNativeScriptsDirectory() -> filesystem::Path {
        return filesystem::Path{ Native( GetAssetsDirectory() ) / kNativeFolder };
    }

    auto ProjectScripts::IsLuaExtension( eastl::string_view extension ) -> bool {
        return extension == "lua" || extension == "luau";
    }

    auto ProjectScripts::GetLuaTypes() -> filesystem::Path {
        return filesystem::Path{ Native( GetCacheDirectory() ) / kLuaTypesFile };
    }

    auto ProjectScripts::GetNativeModule() -> filesystem::Path {
        return filesystem::Path{ Native( GetCacheDirectory() ) / kNativeBuildFolder / kNativeModuleName };
    }

    auto ProjectScripts::GetLuaScriptsDirectory() -> filesystem::Path {
        return filesystem::Path{ Native( GetAssetsDirectory() ) / kLuaFolder };
    }

}// namespace mikoto::scripting
