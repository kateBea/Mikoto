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

#include <algorithm>
#include <string>
#include <vector>

#include <fmt/format.h>

#include <Luau/BuiltinDefinitions.h>
#include <Luau/Frontend.h>

#include <Core/Profiler.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Behaviour/LuaAnalysis.hh>
#include <Scripting/Behaviour/LuaChecker.hh>
#include <Scripting/Behaviour/LuaMachine.hh>

namespace mikoto::scripting {

    static auto FindScripts( const std::filesystem::path &directory ) -> std::vector<std::filesystem::path> {
        std::vector<std::filesystem::path> scripts{};
        std::error_code error{};

        for ( auto entry{ std::filesystem::recursive_directory_iterator{ directory, error } }; !error && entry != std::filesystem::recursive_directory_iterator{}; entry.increment( error ) ) {
            const auto extension{ entry->path().extension() };

            if ( entry->is_regular_file() && ( extension == ".lua" || extension == ".luau" ) ) {
                scripts.push_back( entry->path() );
            }
        }

        std::sort( scripts.begin(), scripts.end() );
        return scripts;
    }

    auto CheckLuaScripts( const std::filesystem::path &scripts ) -> ScriptBuildResult {
        MKT_BEGIN_PROFILER();
        ScriptFiles files{};
        CheckSettings settings{};

        // The older solver: it has no false alarms on scripts without types.
        Luau::Frontend frontend{ Luau::SolverMode::Old, &files, &settings };
        Luau::registerBuiltinGlobals( frontend, frontend.globals );
        const auto definitions{ frontend.loadDefinitionFile( frontend.globals, frontend.globals.globalScope, api::GetLuaTypeDefinitions(), "@mikoto", false ) };
        Luau::freeze( frontend.globals.globalTypes );

        std::string output{ definitions.success ? "" : "The engine's type definitions do not load; the types below are not checked.\n" };
        bool succeeded{ true };

        // Compiles without running, so it needs no time limit.
        LuaMachine machine{ 0.0f };

        for ( const auto &script: FindScripts( scripts ) ) {
            const auto path{ GetModuleName( script ) };
            const auto name{ GetModuleName( std::filesystem::relative( script, scripts ) ) };

            for ( const auto &error: frontend.check( path ).errors ) {
                succeeded = succeeded && Luau::get_if<Luau::SyntaxError>( &error.data ) == nullptr;
                output += fmt::format( "{}({}): {}\n", name, error.location.begin.line + 1, Luau::toString( error ) );
            }

            const auto execution{ machine.Inspect( ReadScript( script ).value_or( std::string{} ) ) };

            if ( execution.mWantsNative ) {
                output += execution.mReason.empty() ? fmt::format( "{}: runs as native code\n", name )
                                                    : fmt::format( "{}: {} native code: {}\n", name, execution.mIsNative ? "partly runs as" : "does not run as", execution.mReason );
            }
        }

        return { .mSucceeded = succeeded, .mOutput = output.c_str() };
    }

}// namespace mikoto::scripting
