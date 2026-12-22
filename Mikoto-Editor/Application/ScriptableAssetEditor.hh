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


#ifndef MIKOTO_EDITOR_SCRIPTABLE_ASSET_EDITOR_HH
#define MIKOTO_EDITOR_SCRIPTABLE_ASSET_EDITOR_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

#include <Scripting/Behaviour/ScriptableAssetFile.hh>

#include <Application/ScriptClassCatalog.hh>

namespace mikoto::editor {

    /**
     * Scriptable assets ( .mktasset ) in the editor: a window that edits an asset's fields with
     * the class's schema, and the Content Browser's Create menu entries for classes marked
     * CreateAssetMenu ( C# ) or with a Menu ( Lua ).
     */
    class ScriptableAssetEditor final {
    public:
        /** Shows @p path in the window ( double-click in the Content Browser ). */
        auto Open( const filesystem::Path &path ) -> void;

        /** Draws the window while an asset is open. */
        auto Draw() -> void;

        /** The Create menu's scriptable asset entries; a chosen entry makes a new file in
         * @p directory with the class defaults and opens it. Returns the new file, if any.
         */
        auto DrawCreateMenu( const filesystem::Path &directory ) -> eastl::optional<filesystem::Path>;

        /** Writes a new asset of @p entry's class with its defaults, under a name not yet taken. */
        MKT_NODISCARD static auto Create( const ScriptClassEntry &entry, const filesystem::Path &directory ) -> eastl::optional<filesystem::Path>;

    private:
        // [Internal usage]
        auto Save() -> void;

    private:
        filesystem::Path mPath{};
        eastl::optional<scripting::ScriptableAssetFile> mFile{};
        bool mOpen{};
        bool mDirty{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_SCRIPTABLE_ASSET_EDITOR_HH
