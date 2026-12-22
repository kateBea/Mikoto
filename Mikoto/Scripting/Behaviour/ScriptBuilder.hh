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


#ifndef MIKOTO_SCRIPTING_SCRIPT_BUILDER_HH
#define MIKOTO_SCRIPTING_SCRIPT_BUILDER_HH

#include <chrono>
#include <filesystem>
#include <future>

#include <EASTL/optional.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scripting {

    struct ScriptBuildResult {
        bool mSucceeded{};

        /** What the compiler printed: its errors and warnings. */
        eastl::string mOutput{};

        core::f64 mSeconds{};
    };

    /**
     * Builds the open project's compiled scripts ( ProjectScripts ) when they change, in the
     * background, as Unity recompiles on a script edit:
     *
     *   C#    dotnet build of the C# project into <cache>/Scripts/CSharp
     *   C++   CMake build of Assets/Scripts/Cpp into one module, MikotoHeaderTool first, as
     *         Unreal builds a game module, into <cache>/Scripts/Native
     *
     * The runtimes reload a build once its file changes ( hot reload with reinstancing ). The
     * editor calls Update each frame; builds of one language run one at a time.
     */
    class ScriptBuilder final {
    public:
        enum class Language : core::u8 {
            eCSharp,
            eNative,
        };

        /** How often Update looks at the scripts' write times. */
        static constexpr std::chrono::milliseconds kCheckInterval{ 500 };

        /** Starts a build when a script is newer than the last build, and reports a finished
         * build to the Console.
         */
        auto Update() -> void;

        /** Builds at the next Update, changed or not. */
        auto RequestBuild() -> void;

        MKT_NODISCARD auto IsBuilding() const -> bool;
        MKT_NODISCARD auto GetLastResult() const -> const eastl::optional<ScriptBuildResult> &;

        /** Counts finished builds, so a view can tell a new result from the last one it showed. */
        MKT_NODISCARD auto GetBuildCount() const -> core::u64;
        MKT_NODISCARD auto GetName() const -> eastl::string_view;

        MKT_NODISCARD static auto Get( Language language ) -> ScriptBuilder &;

    private:
        // [Internal usage]
        explicit ScriptBuilder( Language language );

    private:
        // The build in progress, and the last one.
        Language mLanguage{};
        std::future<ScriptBuildResult> mBuild{};
        eastl::optional<ScriptBuildResult> mLastResult{};

        // What it was built from.
        std::filesystem::file_time_type mBuiltSources{};
        std::chrono::steady_clock::time_point mChecked{};
        std::filesystem::path mProject{};

        core::u64 mBuildCount{};
        bool mRequested{};
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_SCRIPT_BUILDER_HH
