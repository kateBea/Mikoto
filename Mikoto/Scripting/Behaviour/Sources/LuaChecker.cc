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
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <fmt/format.h>

#include <Luau/BuiltinDefinitions.h>
#include <Luau/ConfigResolver.h>
#include <Luau/FileResolver.h>
#include <Luau/Frontend.h>

#include <Core/Profiler.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Behaviour/LuaChecker.hh>
#include <Scripting/Behaviour/LuaMachine.hh>

namespace mikoto::scripting {

    static auto ReadText( const std::filesystem::path &path ) -> std::optional<std::string> {
        std::ifstream stream{ path, std::ios::binary };
        std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        return stream ? std::optional{ std::move( text ) } : std::nullopt;
    }

    // Module names are paths.
    class ScriptFiles final : public Luau::FileResolver {
    public:
        auto readSource( const Luau::ModuleName &name ) -> std::optional<Luau::SourceCode> override {
            auto text{ ReadText( std::filesystem::u8path( name ) ) };

            if ( !text ) {
                return std::nullopt;
            }

            return Luau::SourceCode{ std::move( *text ), Luau::SourceCode::Module };
        }
    };

    class CheckSettings final : public Luau::ConfigResolver {
    public:
        CheckSettings() {
            mConfig.mode = Luau::Mode::Nonstrict;
        }

        auto getConfig( const Luau::ModuleName &, const Luau::TypeCheckLimits & ) const -> const Luau::Config & override {
            return mConfig;
        }

    private:
        Luau::Config mConfig{};
    };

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

    static auto GetName( const std::filesystem::path &path ) -> std::string {
        const auto utf8{ path.generic_u8string() };
        return { reinterpret_cast<const char *>( utf8.data() ), utf8.size() };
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
            const auto path{ GetName( script ) };
            const auto name{ GetName( std::filesystem::relative( script, scripts ) ) };

            for ( const auto &error: frontend.check( path ).errors ) {
                succeeded = succeeded && Luau::get_if<Luau::SyntaxError>( &error.data ) == nullptr;
                output += fmt::format( "{}({}): {}\n", name, error.location.begin.line + 1, Luau::toString( error ) );
            }

            const auto execution{ machine.Inspect( ReadText( script ).value_or( std::string{} ) ) };

            if ( execution.mWantsNative ) {
                output += execution.mReason.empty() ? fmt::format( "{}: runs as native code\n", name )
                                                    : fmt::format( "{}: {} native code: {}\n", name, execution.mIsNative ? "partly runs as" : "does not run as", execution.mReason );
            }
        }

        return { .mSucceeded = succeeded, .mOutput = output.c_str() };
    }

}// namespace mikoto::scripting
