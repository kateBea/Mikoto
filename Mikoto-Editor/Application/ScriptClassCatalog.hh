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


#ifndef MIKOTO_EDITOR_SCRIPT_CLASS_CATALOG_HH
#define MIKOTO_EDITOR_SCRIPT_CLASS_CATALOG_HH

#include <chrono>

#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

#include <Scripting/Script.hh>
#include <Scripting/Behaviour/BehaviourSchema.hh>

namespace mikoto::editor {

    /** A behaviour or scriptable asset class of the project, with where it comes from. */
    struct ScriptClassEntry {
        scripting::ScriptLanguage mLanguage{ scripting::ScriptLanguage::eCSharp };

        /** As a behaviour slot saves it, relative to the project: the C# project, the C++ scripts
         * folder, or the Lua file or script graph.
         */
        filesystem::Path mSource{};

        scripting::BehaviourSchema mSchema{};
    };

    /**
     * The open project's script classes ( ProjectScripts ) for the editor's menus and Inspector:
     * the C# project's build, the C++ module's and every Lua file's and script graph's. The
     * runtimes keep what they read until a file changes, so a refresh only rescans the folder;
     * it runs at most once per kRescanInterval, and at once for another project.
     */
    class ScriptClassCatalog final {
    public:
        static constexpr std::chrono::milliseconds kRescanInterval{ 1000 };

        /** Rescans the project when the interval has passed. */
        auto Refresh() -> void;

        MKT_NODISCARD auto GetClasses() const -> eastl::span<const ScriptClassEntry>;

        /** The class a slot or asset names; Lua's class is its file. */
        MKT_NODISCARD auto Find( scripting::ScriptLanguage language, const filesystem::Path &source, eastl::string_view className ) const -> const ScriptClassEntry *;

        MKT_NODISCARD static auto Get() -> ScriptClassCatalog &;

    private:
        eastl::vector<ScriptClassEntry> mClasses{};
        filesystem::Path mScannedProject{};
        std::chrono::steady_clock::time_point mScanned{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_SCRIPT_CLASS_CATALOG_HH
