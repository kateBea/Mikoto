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
#include <string>
#include <system_error>
#include <vector>

#include <EASTL/optional.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_stdinc.h>

#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Rhi/Utility.hh>

#include <Application/EditorRestart.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <windows.h>
#endif

namespace mikoto::editor {
    using namespace core;

    // Everything goes through the environment: a debugger that starts the editor for us passes that on as it is.
    static constexpr cstr kProjectVariable{ "MIKOTO_STARTUP_PROJECT" };
    static constexpr cstr kGraphicsApiVariable{ "MIKOTO_STARTUP_API" };

    static auto GetRequest() -> eastl::optional<RestartRequest> & {
        static eastl::optional<RestartRequest> request{};
        return request;
    }

    // SDL and the paths in the environment take UTF-8.
    MKT_NODISCARD static auto ToUtf8( const std::filesystem::path &path ) -> std::string {
        const auto text{ path.u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    MKT_NODISCARD static auto GetExecutable() -> std::filesystem::path {
#if defined( MIKOTO_PLATFORM_WINDOWS )
        constexpr DWORD kLongestPath{ 32768 };
        std::wstring path( kLongestPath, L'\0' );
        path.resize( GetModuleFileNameW( nullptr, path.data(), kLongestPath ) );
        return path;
#else
        std::error_code error{};
        return std::filesystem::read_symlink( "/proc/self/exe", error );
#endif
    }

    auto RequestRestart( RestartRequest request ) -> void {
        GetRequest() = eastl::move( request );
    }

    auto CancelRestart() -> void {
        GetRequest().reset();
    }

    static bool sIsStartupProjectTaken{};

    auto TakeStartupProject() -> filesystem::Path {
        const auto *project{ eastl::exchange( sIsStartupProjectTaken, true ) ? nullptr : SDL_getenv( kProjectVariable ) };
        return project ? filesystem::Path{ project } : filesystem::Path{};
    }

    auto HasStartupProject() -> bool {
        return !sIsStartupProjectTaken && SDL_getenv( kProjectVariable ) != nullptr;
    }

    auto GetStartupGraphicsApi() -> eastl::optional<renderer::rhi::GraphicsAPI> {
        const auto *name{ SDL_getenv( kGraphicsApiVariable ) };
        const auto api{ renderer::rhi::InferAPI( name ? name : "" ) };
        return api == renderer::rhi::GraphicsAPI::eInvalid ? eastl::nullopt : eastl::optional<renderer::rhi::GraphicsAPI>{ api };
    }

    auto RunRequestedRestart() -> void {
        MKT_BEGIN_PROFILER();
        const auto request{ eastl::exchange( GetRequest(), eastl::nullopt ) };

        if ( !request ) {
            return;
        }

        std::error_code error{};
        const auto executable{ ToUtf8( GetExecutable() ) };
        const auto folder{ ToUtf8( std::filesystem::current_path( error ) ) };
        std::vector<std::string> arguments{ executable };

        // Nsight puts itself into programs that it starts.
        if ( request->mDebugger == renderer::FrameDebuggerType::eNsight ) {
            const auto launcher{ renderer::FindFrameDebugger( request->mDebugger ) };
            arguments = { ToUtf8( launcher.GetPathTyped<std::filesystem::path>() ), "--exe", executable, "--working-dir", folder };
        }

        std::vector<const char *> pointers{};

        for ( const auto &argument: arguments ) {
            pointers.push_back( argument.c_str() );
        }

        pointers.push_back( nullptr );

        const eastl::unique_ptr<SDL_Environment, decltype( &SDL_DestroyEnvironment )> environment{ SDL_CreateEnvironment( true ), &SDL_DestroyEnvironment };
        const auto properties{ SDL_CreateProperties() };

        if ( !environment || !properties ) {
            MKT_CORE_LOGGER_ERROR( "The editor could not start again: {}", SDL_GetError() );
            return;
        }

        const auto project{ request->mProject.IsEmpty() ? std::string{} : ToUtf8( request->mProject.GetPathTyped<std::filesystem::path>() ) };
        const auto *api{ request->mApi ? renderer::rhi::GetGraphicsApiKey( *request->mApi ) : nullptr };
        ( void )SDL_SetEnvironmentVariable( environment.get(), kProjectVariable, project.c_str(), true );
        ( void )SDL_SetEnvironmentVariable( environment.get(), kGraphicsApiVariable, api ? api : "", true );
        ( void )SDL_SetEnvironmentVariable( environment.get(), renderer::kFrameDebuggerVariable, renderer::GetFrameDebuggerKey( request->mDebugger ), true );

        SDL_SetPointerProperty( properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, pointers.data() );
        SDL_SetPointerProperty( properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment.get() );
        SDL_SetStringProperty( properties, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, folder.c_str() );
        SDL_SetBooleanProperty( properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true );

        // Letting go of it doesn't end it.
        if ( auto *process{ SDL_CreateProcessWithProperties( properties ) } ) {
            SDL_DestroyProcess( process );
        }
        else {
            MKT_CORE_LOGGER_ERROR( "The editor could not start again: {}", SDL_GetError() );
        }

        SDL_DestroyProperties( properties );
    }
}// namespace mikoto::editor
