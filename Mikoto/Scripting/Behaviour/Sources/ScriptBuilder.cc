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
#include <functional>
#include <iterator>
#include <optional>
#include <regex>
#include <string>
#include <system_error>
#include <vector>

#include <SDL3/SDL.h>

#include <EASTL/unique_ptr.h>

#include <fmt/format.h>

#include <Engine/RuntimeConsole.hh>

#include <Filesystem/Path.hh>

#if defined( _WIN32 )
#include <Platform/Windows/Windows.hh>
#endif

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Behaviour/ScriptBuilder.hh>
#include <Scripting/Behaviour/LuaChecker.hh>

namespace mikoto::scripting {

    static constexpr const char *kSdkFolder{ "Resources/NativeScriptSDK" };
    static constexpr const char *kNativeConfiguration{ "RelWithDebInfo" };
    static constexpr const char *kCSharpConfiguration{ "Debug" };
    static constexpr const char *kDotnet{ "dotnet" };
    static constexpr eastl::string_view kConsoleCategory{ "Script" };

#if defined( _WIN32 )
    static constexpr const char *kHeaderTool{ "bin/MikotoHeaderTool.exe" };
#else
    static constexpr const char *kHeaderTool{ "bin/MikotoHeaderTool" };
#endif

    // The files whose change rebuilds each language's scripts.
    static constexpr std::string_view kNativeExtensions[]{ ".cpp", ".cc", ".hh", ".h", ".hpp" };
    static constexpr std::string_view kCSharpExtensions[]{ ".cs", ".csproj", ".props" };
    static constexpr std::string_view kLuaExtensions[]{ ".lua", ".luau" };

    // Build output inside a C# project's folder, which a change there must not count as.
    static constexpr std::string_view kSkippedFolders[]{ "bin", "obj" };

    // The C++ module's CMake build lives in the temp folder, one per project. MSBuild's file
    // tracker fails on paths past MAX_PATH ( FTK1011 ), and CMake's try-compile folders nested in
    // a project's cache pass it easily.
    static constexpr const char *kNativeBuildFolder{ "MikotoNativeScripts" };

    // Written once CMake has configured the build; without it a failed configure is rerun from scratch.
    static constexpr const char *kConfiguredMarker{ "MikotoConfigured" };

    // The C++ module's build, written beside it. MikotoHeaderTool runs first and only when a header
    // changed; its output is one source of the module.
    //
    // A debugger keeps the symbols ( .pdb ) of every module it has seen open until it detaches, and
    // the linker cannot write a file that is open. So the module names its symbols without their
    // folder: the debugger takes the copy beside the module that runs ( NativeBehaviourRuntime ),
    // and the file here stays free for the next build.
    // https://learn.microsoft.com/en-us/cpp/build/reference/pdbaltpath-use-alternate-pdb-path
    static constexpr const char *kModuleCMakeLists{ R"cmake(# Written by the Mikoto editor ( ScriptBuilder.cc ); do not edit.
cmake_minimum_required(VERSION 3.20)
project(MikotoScripts LANGUAGES CXX)

file(GLOB_RECURSE MIKOTO_SCRIPT_SOURCES CONFIGURE_DEPENDS "${MIKOTO_SCRIPTS}/*.cpp" "${MIKOTO_SCRIPTS}/*.cc")
file(GLOB_RECURSE MIKOTO_SCRIPT_HEADERS CONFIGURE_DEPENDS "${MIKOTO_SCRIPTS}/*.hh" "${MIKOTO_SCRIPTS}/*.h" "${MIKOTO_SCRIPTS}/*.hpp")
set(MIKOTO_REFLECTION "${CMAKE_BINARY_DIR}/MikotoReflection.gen.cc")

add_custom_command(
    OUTPUT "${MIKOTO_REFLECTION}"
    COMMAND "${MIKOTO_HEADER_TOOL}" "${MIKOTO_REFLECTION}" ${MIKOTO_SCRIPT_HEADERS}
    DEPENDS ${MIKOTO_SCRIPT_HEADERS} "${MIKOTO_HEADER_TOOL}"
    COMMENT "MikotoHeaderTool: reflecting the scripts' headers"
    VERBATIM)

add_library(MikotoScripts MODULE ${MIKOTO_SCRIPT_SOURCES} "${MIKOTO_REFLECTION}")
target_compile_features(MikotoScripts PRIVATE cxx_std_20)
target_include_directories(MikotoScripts PRIVATE "${MIKOTO_NATIVE_SDK}" "${MIKOTO_SCRIPTS}")
set_target_properties(MikotoScripts PROPERTIES
    PREFIX "" SUFFIX ".mktnative"
    PDB_NAME "MikotoScripts.mktnative"
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES
    RUNTIME_OUTPUT_DIRECTORY "$<1:${MIKOTO_OUTPUT}>"
    LIBRARY_OUTPUT_DIRECTORY "$<1:${MIKOTO_OUTPUT}>")

if(MSVC)
    target_compile_options(MikotoScripts PRIVATE /utf-8 /EHsc /permissive- /Zc:__cplusplus)
    target_link_options(MikotoScripts PRIVATE "/PDBALTPATH:%_PDB%")
endif()
)cmake" };

    // Runs a command with its arguments kept apart from any shell, capturing what it prints.
    // https://wiki.libsdl.org/SDL3/SDL_CreateProcessWithProperties
    static auto RunProcess( const std::vector<std::string> &arguments, std::string &output ) -> bool {
        std::vector<const char *> pointers{};

        for ( const auto &argument: arguments ) {
            pointers.push_back( argument.c_str() );
        }

        pointers.push_back( nullptr );
        const auto properties{ SDL_CreateProperties() };

        if ( !properties ) {
            output += SDL_GetError();
            return false;
        }

        SDL_SetPointerProperty( properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, pointers.data() );
        SDL_SetNumberProperty( properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP );
        SDL_SetBooleanProperty( properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true );
#if defined( _WIN32 )
        // An application without a console would open one for every build.
        SDL_SetBooleanProperty( properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true );
#endif
        const eastl::unique_ptr<SDL_Process, decltype( &SDL_DestroyProcess )> process{ SDL_CreateProcessWithProperties( properties ), &SDL_DestroyProcess };
        SDL_DestroyProperties( properties );

        if ( !process ) {
            output += SDL_GetError();
            return false;
        }

#if defined( _WIN32 )
        // SDL doesn't tell how a background process ended.
        const auto id{ static_cast<DWORD>( SDL_GetNumberProperty( SDL_GetProcessProperties( process.get() ), SDL_PROP_PROCESS_PID_NUMBER, 0 ) ) };
        const eastl::unique_ptr<void, decltype( &CloseHandle )> handle{ OpenProcess( PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id ), &CloseHandle };
#endif

        int exitCode{};
        core::usize size{};
        const eastl::unique_ptr<void, decltype( &SDL_free )> printed{ SDL_ReadProcess( process.get(), &size, &exitCode ), &SDL_free };

        if ( printed ) {
            output.append( static_cast<const char *>( printed.get() ), size );
        }

#if defined( _WIN32 )
        DWORD code{ EXIT_FAILURE };
        exitCode = handle && GetExitCodeProcess( handle.get(), &code ) ? static_cast<int>( code ) : EXIT_FAILURE;
#endif

        return printed && exitCode == 0;
    }

    static auto GetSdkDirectory() -> std::filesystem::path {
        const auto *base{ SDL_GetBasePath() };
        return ( base ? std::filesystem::u8path( base ) : std::filesystem::current_path() ) / kSdkFolder;
    }

    // The newest write time of the scripts, or nothing when there are none.
    template<std::size_t Count>
    static auto GetNewestScript( const std::filesystem::path &directory, const std::string_view ( &extensions )[Count] ) -> std::optional<std::filesystem::file_time_type> {
        std::optional<std::filesystem::file_time_type> newest{};
        std::error_code error{};

        for ( auto entry{ std::filesystem::recursive_directory_iterator{ directory, error } }; !error && entry != std::filesystem::recursive_directory_iterator{};
              entry.increment( error ) ) {
            const auto name{ entry->path().filename().string() };

            if ( entry->is_directory() && std::find( std::begin( kSkippedFolders ), std::end( kSkippedFolders ), name ) != std::end( kSkippedFolders ) ) {
                entry.disable_recursion_pending();
                continue;
            }

            const auto extension{ entry->path().extension().string() };
            const bool script{ std::find( std::begin( extensions ), std::end( extensions ), extension ) != std::end( extensions ) };

            if ( entry->is_regular_file() && script ) {
                newest = newest ? std::max( *newest, entry->last_write_time() ) : entry->last_write_time();
            }
        }

        return newest;
    }

    // The folders outside of its own that a C# project takes sources from, as in <Compile Include="../../../Shared/*.cs"/>.
    static auto GetLinkedFolders( const std::filesystem::path &project ) -> std::vector<std::filesystem::path> {
        static const std::regex kInclude{ R"re(<Compile\s+Include\s*=\s*"([^"*?]*)[^"]*")re" };

        std::ifstream stream{ project, std::ios::binary };
        const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        std::vector<std::filesystem::path> folders{};

        for ( auto it{ std::sregex_iterator{ text.begin(), text.end(), kInclude } }; it != std::sregex_iterator{}; ++it ) {
            auto include{ ( *it )[1].str() };
            std::replace( include.begin(), include.end(), '\\', '/' );
            const auto folder{ ( project.parent_path() / std::filesystem::u8path( include ) ).lexically_normal().parent_path() };

            if ( std::find( folders.begin(), folders.end(), folder ) == folders.end() ) {
                folders.push_back( folder );
            }
        }

        return folders;
    }

    static auto WriteIfChanged( const std::filesystem::path &path, std::string_view text ) -> void {
        std::ifstream existing{ path, std::ios::binary };
        const std::string current{ std::istreambuf_iterator<char>{ existing }, std::istreambuf_iterator<char>{} };

        if ( existing && current == text ) {
            return;
        }

        std::ofstream stream{ path, std::ios::binary | std::ios::trunc };
        stream << text;
    }

    // A short build folder for the module in @p directory, the same on every run.
    static auto GetNativeBuildDirectory( const std::filesystem::path &directory ) -> std::filesystem::path {
        std::error_code error{};
        const auto temp{ std::filesystem::temp_directory_path( error ) };
        const auto key{ std::hash<std::string>{}( directory.generic_string() ) };
        return ( error ? directory : temp / kNativeBuildFolder ) / fmt::format( "{:016x}", key );
    }

    // The C++ module: CMake configures once, then builds incrementally.
    static auto BuildNative( const std::filesystem::path &scripts, const std::filesystem::path &module, const std::string &cmake ) -> ScriptBuildResult {
        const auto directory{ module.parent_path() };
        const auto build{ GetNativeBuildDirectory( directory ) };
        const auto sdk{ GetSdkDirectory() };
        std::error_code error{};
        std::filesystem::create_directories( directory, error );
        WriteIfChanged( directory / "CMakeLists.txt", kModuleCMakeLists );

        std::string output{};

        if ( !std::filesystem::exists( build / kConfiguredMarker ) ) {
            // A configure that stopped halfway leaves a cache but no build system.
            std::filesystem::remove_all( build, error );

            const std::vector<std::string> configure{ cmake, "-S", directory.string(), "-B", build.string(),
                "-DMIKOTO_SCRIPTS=" + scripts.generic_string(), "-DMIKOTO_NATIVE_SDK=" + ( sdk / "Mikoto" ).generic_string(),
                "-DMIKOTO_HEADER_TOOL=" + ( sdk / kHeaderTool ).generic_string(), "-DMIKOTO_OUTPUT=" + directory.generic_string(),
                std::string{ "-DCMAKE_BUILD_TYPE=" } + kNativeConfiguration };

            if ( !RunProcess( configure, output ) ) {
                return { .mSucceeded = false, .mOutput = output.c_str() };
            }

            WriteIfChanged( build / kConfiguredMarker, directory.generic_string() );
        }

        const bool built{ RunProcess( { cmake, "--build", build.string(), "--config", kNativeConfiguration }, output ) };
        return { .mSucceeded = built, .mOutput = output.c_str() };
    }

    // MSBuild gives these a meaning of their own in a property's value: a folder named "15,000 lights" ends at its comma.
    // https://learn.microsoft.com/en-us/visualstudio/msbuild/msbuild-special-characters
    static constexpr std::string_view kMsBuildSpecialCharacters{ "%$@';,()*?" };

    static auto EscapeForMsBuild( std::string_view text ) -> std::string {
        std::string escaped{};

        for ( const char character: text ) {
            if ( kMsBuildSpecialCharacters.find( character ) != std::string_view::npos ) {
                escaped += fmt::format( "%{:02X}", static_cast<core::u32>( character ) );
            }
            else {
                escaped += character;
            }
        }

        return escaped;
    }

    // The C# project, built into the cache so the output path is known whatever the project says.
    static auto BuildCSharp( const std::filesystem::path &project, const std::filesystem::path &assembly ) -> ScriptBuildResult {
        std::string output{};
        const auto folder{ EscapeForMsBuild( assembly.parent_path().string() ) };
        const bool built{ RunProcess( { kDotnet, "build", project.string(), "-c", kCSharpConfiguration, "-o", folder, "-nologo", "-v", "q" }, output ) };
        return { .mSucceeded = built, .mOutput = output.c_str() };
    }

    ScriptBuilder::ScriptBuilder( Language language ) : mLanguage{ language } {
    }

    auto ScriptBuilder::Get( Language language ) -> ScriptBuilder & {
        static ScriptBuilder csharp{ Language::eCSharp };
        static ScriptBuilder native{ Language::eNative };
        static ScriptBuilder lua{ Language::eLua };

        switch ( language ) {
            case Language::eCSharp: return csharp;
            case Language::eNative: return native;
            default: return lua;
        }
    }

    auto ScriptBuilder::GetName() const -> eastl::string_view {
        switch ( mLanguage ) {
            case Language::eCSharp: return "C# scripts";
            case Language::eNative: return "C++ scripts";
            default: return "Lua scripts";
        }
    }

    auto ScriptBuilder::IsBuilding() const -> bool {
        return mBuild.valid() && mBuild.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready;
    }

    auto ScriptBuilder::GetLastResult() const -> const eastl::optional<ScriptBuildResult> & {
        return mLastResult;
    }

    auto ScriptBuilder::GetBuildCount() const -> core::u64 {
        return mBuildCount;
    }

    auto ScriptBuilder::RequestBuild() -> void {
        mRequested = true;
    }

    auto ScriptBuilder::GetPaths() const -> Paths {
        const auto toPath{ []( const filesystem::Path &path ) { return path.GetPathTyped<std::filesystem::path>(); } };

        switch ( mLanguage ) {
            case Language::eCSharp: {
                const auto project{ ProjectScripts::GetCSharpProject() };
                return { .mProject = toPath( project ), .mSources = toPath( project ).parent_path(), .mOutput = toPath( ProjectScripts::GetCSharpAssembly( project ) ) };
            }
            case Language::eNative: {
                const auto sources{ toPath( ProjectScripts::GetNativeScriptsDirectory() ) };
                return { .mProject = sources, .mSources = sources, .mOutput = toPath( ProjectScripts::GetNativeModule() ) };
            }
            default: {
                const auto sources{ toPath( ProjectScripts::GetLuaScriptsDirectory() ) };
                return { .mProject = sources, .mSources = sources };
            }
        }
    }

    auto ScriptBuilder::FindNewestSource( const Paths &paths ) const -> eastl::optional<std::filesystem::file_time_type> {
        auto newest{ mLanguage == Language::eCSharp   ? GetNewestScript( paths.mSources, kCSharpExtensions )
                           : mLanguage == Language::eNative ? GetNewestScript( paths.mSources, kNativeExtensions )
                                                            : GetNewestScript( paths.mSources, kLuaExtensions ) };

        if ( mLanguage == Language::eCSharp ) {
            for ( const auto &folder: GetLinkedFolders( paths.mProject ) ) {
                if ( const auto linked{ GetNewestScript( folder, kCSharpExtensions ) } ) {
                    newest = newest ? std::max( *newest, *linked ) : *linked;
                }
            }
        }

        return newest ? eastl::make_optional( *newest ) : eastl::nullopt;
    }

    auto ScriptBuilder::Build( Language language, const Paths &paths, const std::string &cmake ) -> ScriptBuildResult {
        switch ( language ) {
            case Language::eCSharp: return BuildCSharp( paths.mProject, paths.mOutput );
            case Language::eNative: return BuildNative( paths.mSources, paths.mOutput, cmake );
            default: return CheckLuaScripts( paths.mSources );
        }
    }

    auto ScriptBuilder::Report() const -> void {
        auto *console{ engine::RuntimeConsole::GetPtr() };

        if ( !console ) {
            return;
        }

        const auto verb{ mLanguage == Language::eLua ? "checked" : "built" };

        if ( !mLastResult->mSucceeded ) {
            console->AddLog( engine::ConsoleLogLevel::eError, fmt::format( "{}: errors\n{}", GetName().data(), mLastResult->mOutput.c_str() ).c_str(), kConsoleCategory );
        }
        else if ( mLanguage == Language::eLua && !mLastResult->mOutput.empty() ) {
            console->AddLog( engine::ConsoleLogLevel::eWarning, fmt::format( "{} {}:\n{}", GetName().data(), verb, mLastResult->mOutput.c_str() ).c_str(), kConsoleCategory );
        }
        else {
            console->AddLog( engine::ConsoleLogLevel::eInfo, fmt::format( "{} {}.", GetName().data(), verb ).c_str(), kConsoleCategory );
        }
    }

    auto ScriptBuilder::Update() -> void {
        // A finished build reports on the engine thread, where the Console lives.
        if ( mBuild.valid() && !IsBuilding() ) {
            mLastResult = mBuild.get();
            ++mBuildCount;

            Report();
        }

        const auto now{ std::chrono::steady_clock::now() };

        if ( IsBuilding() || now - mChecked < kCheckInterval || ProjectScripts::GetDirectory().IsEmpty() ) {
            return;
        }

        mChecked = now;
        const auto paths{ GetPaths() };

        // Another project: what was built belongs to the old one; the build output's time says
        // which scripts it already has.
        if ( paths.mProject != mProject ) {
            mProject = paths.mProject;
            std::error_code error{};
            mBuiltSources = std::filesystem::last_write_time( paths.mOutput, error );
            mBuiltSources = error ? std::filesystem::file_time_type{} : mBuiltSources;
        }

        if ( mLanguage == Language::eCSharp && !std::filesystem::exists( paths.mProject ) ) {
            return;
        }

        const auto newest{ FindNewestSource( paths ) };

        if ( !newest || ( *newest <= mBuiltSources && !mRequested ) ) {
            return;
        }

        mBuiltSources = *newest;
        mRequested = false;

        const filesystem::Path configuredCMake{ MIKOTO_NATIVE_CMAKE_COMMAND };
        const std::string cmake{ configuredCMake.IsFile() ? configuredCMake.GetC_Str() : "cmake" };

        mBuild = std::async( std::launch::async, [language = mLanguage, paths, cmake] {
            const auto started{ std::chrono::steady_clock::now() };
            auto result{ Build( language, paths, cmake ) };
            result.mSeconds = std::chrono::duration<core::f64>( std::chrono::steady_clock::now() - started ).count();
            return result;
        } );
    }

}// namespace mikoto::scripting
