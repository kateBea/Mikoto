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


#ifndef MIKOTO_SCRIPTING_SCRIPTABLE_ASSET_FILE_HH
#define MIKOTO_SCRIPTING_SCRIPTABLE_ASSET_FILE_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

#include <Scripting/Script.hh>

namespace mikoto::scripting {

    /** The extension of scriptable asset files. */
    inline constexpr eastl::string_view kScriptableAssetExtension{ "mktasset" };

    /**
     * A scriptable asset ( Unity's ScriptableObject ): data of a script class saved as a
     * .mktasset file and shared by every behaviour that references it. The file is JSON:
     *
     *     { "Type": "MikotoScriptableAsset", "Version": 1, "Language": "CSharp",
     *       "Source": "<assembly or Lua file>", "Class": "Game.Difficulty", "Fields": { ... } }
     *
     * Fields use the behaviours' saved form ( BehaviourSchema.hh ). The C# host reads the file
     * itself ( ScriptableAsset.cs ), so the format stays plain.
     */
    struct ScriptableAssetFile {
        ScriptLanguage mLanguage{ ScriptLanguage::eCSharp };

        /** As a behaviour slot's: the C# project or the Lua file; relative to the project in
         * the file, absolute here.
         */
        filesystem::Path mSource{};

        /** C#: the full type name. Lua: empty, the file is the class. */
        eastl::string mClassName{};

        /** Field values by name ( JSON object ); fields left out keep the class default. */
        eastl::string mFields{ "{}" };

        /** The file, or nothing when it is missing or not a scriptable asset ( logged ). */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::optional<ScriptableAssetFile>;

        /** Writes the file; false when it cannot be written ( logged ). */
        auto Save( const filesystem::Path &path ) const -> bool;
    };

    /** The names files and scenes give script languages ( "Lua", "CSharp", "Cpp" ). */
    MKT_NODISCARD auto GetScriptLanguageName( ScriptLanguage language ) -> eastl::string_view;
    MKT_NODISCARD auto ParseScriptLanguageName( eastl::string_view name ) -> eastl::optional<ScriptLanguage>;

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_SCRIPTABLE_ASSET_FILE_HH
