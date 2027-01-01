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

#ifndef MIKOTO_SCRIPTING_LUA_ANALYSIS_HH
#define MIKOTO_SCRIPTING_LUA_ANALYSIS_HH

#include <filesystem>
#include <optional>
#include <string>

#include <Luau/ConfigResolver.h>
#include <Luau/FileResolver.h>

#include <Core/Core.hh>

// What Luau's own analysis needs from the engine. Only for the sources that use it.

namespace mikoto::scripting {

    /** The whole file, or nothing when it can't be read. */
    MKT_NODISCARD auto ReadScript( const std::filesystem::path &path ) -> std::optional<std::string>;

    /** The name of a script's module: its path, as UTF-8 with forward slashes. */
    MKT_NODISCARD auto GetModuleName( const std::filesystem::path &path ) -> std::string;

    /** Reads scripts from their files, but for one whose text is being edited. */
    class ScriptFiles final : public Luau::FileResolver {
    public:
        auto SetEdited( const Luau::ModuleName &name, std::string text ) -> void;

        MKT_NODISCARD auto readSource( const Luau::ModuleName &name ) -> std::optional<Luau::SourceCode> override;

    private:
        Luau::ModuleName mEdited{};
        std::string mText{};
    };

    /** Checks a script loosely unless it asks for more. */
    class CheckSettings final : public Luau::ConfigResolver {
    public:
        CheckSettings();

        MKT_NODISCARD auto getConfig( const Luau::ModuleName &name, const Luau::TypeCheckLimits &limits ) const -> const Luau::Config & override;

    private:
        Luau::Config mConfig{};
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_LUA_ANALYSIS_HH
