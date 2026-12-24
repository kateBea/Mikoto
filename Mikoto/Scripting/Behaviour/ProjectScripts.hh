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


#ifndef MIKOTO_SCRIPTING_PROJECT_SCRIPTS_HH
#define MIKOTO_SCRIPTING_PROJECT_SCRIPTS_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::scripting {

    /**
     * Where the open project keeps its scripts and their builds. The editor and the runtime set
     * the project when it opens.
     *
     * @code{.unparsed}
     *   Assets/Scripts/CSharp/           the C# project; behaviour slots name it as their source
     *   Assets/Scripts/Cpp/              the C++ scripts; slots name the folder
     *   Assets/Scripts/Lua/              Lua scripts; slots name the file
     *   <cache>/Scripts/CSharp/          the C# project's build
     *   <cache>/Scripts/Native/          the C++ module's build
     * @endcode
     *
     * Paths that scripts and saved fields hold ( assets, scriptable assets, prefabs ) are
     * relative to the project's folder, so a project can move.
     */
    class ProjectScripts final {
    public:
        static auto SetProject( const filesystem::Path &directory, const filesystem::Path &assets, const filesystem::Path &cache ) -> void;

        /** The editor says so at startup; Application.IsEditor reads it. */
        static auto SetEditor( bool editor ) -> void;
        MKT_NODISCARD static auto IsEditor() -> bool;

        MKT_NODISCARD static auto GetDirectory() -> const filesystem::Path &;
        MKT_NODISCARD static auto GetCacheDirectory() -> const filesystem::Path &;
        MKT_NODISCARD static auto GetAssetsDirectory() -> const filesystem::Path &;

        /** A path relative to the project, made absolute; an absolute path stays as it is. */
        MKT_NODISCARD static auto Resolve( eastl::string_view path ) -> filesystem::Path;
        MKT_NODISCARD static auto Resolve( const filesystem::Path &path ) -> filesystem::Path;
        MKT_NODISCARD static auto Resolve( core::cstr path ) -> filesystem::Path;

        /** A path as scripts save it: relative to the project, with '/'. A path outside the
         * project stays absolute.
         */
        MKT_NODISCARD static auto MakeRelative( const filesystem::Path &path ) -> eastl::string;

        /** The C# project ( an existing .csproj in Assets/Scripts/CSharp, else Mikoto.Scripts.csproj there ). */
        MKT_NODISCARD static auto GetCSharpProject() -> filesystem::Path;

        /** The build of a C# project: `<cache>/Scripts/CSharp/<project name>.dll`. */
        MKT_NODISCARD static auto GetCSharpAssembly( const filesystem::Path &project ) -> filesystem::Path;

        /** "lua" or "luau", as Path::GetNormalizedExtension gives them. */
        MKT_NODISCARD static auto IsLuaExtension( eastl::string_view extension ) -> bool;

        /** The engine's API as Luau types, for code editors: `<cache>/Scripts/Lua/mikoto.d.luau`. */
        MKT_NODISCARD static auto GetLuaTypes() -> filesystem::Path;

        MKT_NODISCARD static auto GetNativeModule() -> filesystem::Path;
        MKT_NODISCARD static auto GetLuaScriptsDirectory() -> filesystem::Path;
        MKT_NODISCARD static auto GetNativeScriptsDirectory() -> filesystem::Path;
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_PROJECT_SCRIPTS_HH
