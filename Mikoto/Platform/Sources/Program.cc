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

#include <array>
#include <cstdlib>
#include <mutex>
#include <string_view>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

#include <EASTL/unique_ptr.h>

#include <Core/Types.hh>

#include <Platform/Program.hh>

#if defined( _WIN32 )
#include <Platform/Windows/Windows.hh>
#endif

namespace mikoto::platform {

    using ProcessHandle = eastl::unique_ptr<SDL_Process, decltype( &SDL_DestroyProcess )>;
    using EnvironmentHandle = eastl::unique_ptr<SDL_Environment, decltype( &SDL_DestroyEnvironment )>;

    // A program that doesn't read yet makes its input wait.
    static constexpr core::u32 kInputWaitMilliseconds{ 1 };

    // How long to wait for more of what a program prints.
    static constexpr core::u32 kOutputWaitMilliseconds{ 15 };

    auto ProgramResult::IsSuccess() const -> bool {
        return mIsStarted && mExitCode == 0;
    }

    // One at a time: on Windows a program that starts meanwhile would get the pipes of this one too, and what this
    // one prints would only end together with the other.
    // https://devblogs.microsoft.com/oldnewthing/20111216-00/?p=8873
    static auto StartProcess( const ProgramCall &call, SDL_Environment *environment, const bool isHeard = true ) -> SDL_Process * {
        static std::mutex sMutex{};
        const std::lock_guard lock{ sMutex };
        std::vector<const char *> arguments{};

        for ( const auto &argument: call.mArguments ) {
            arguments.push_back( argument.c_str() );
        }

        arguments.push_back( nullptr );
        const auto properties{ SDL_CreateProperties() };

        if ( !properties ) {
            return nullptr;
        }

        SDL_SetPointerProperty( properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, arguments.data() );
        SDL_SetNumberProperty( properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, call.mInput.empty() ? SDL_PROCESS_STDIO_NULL : SDL_PROCESS_STDIO_APP );
        SDL_SetNumberProperty( properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, isHeard ? SDL_PROCESS_STDIO_APP : SDL_PROCESS_STDIO_NULL );

        if ( isHeard && call.mKeepsErrors ) {
            SDL_SetBooleanProperty( properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true );
        }
        else {
            SDL_SetNumberProperty( properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL );
        }

        if ( environment ) {
            SDL_SetPointerProperty( properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment );
        }

#if defined( _WIN32 )
        // An application without a console would open one for every program.
        const bool isInBackground{ true };
#else
        const bool isInBackground{ !isHeard };
#endif
        SDL_SetBooleanProperty( properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, isInBackground );

        auto *process{ SDL_CreateProcessWithProperties( properties ) };
        SDL_DestroyProperties( properties );
        return process;
    }

    static auto WriteInput( SDL_Process *process, std::string_view input ) -> void {
        auto *stream{ SDL_GetProcessInput( process ) };

        if ( !stream ) {
            return;
        }

        while ( !input.empty() ) {
            const auto written{ SDL_WriteIO( stream, input.data(), input.size() ) };
            input.remove_prefix( written );

            if ( written == 0 ) {
                // It ended without reading everything.
                if ( SDL_GetIOStatus( stream ) != SDL_IO_STATUS_NOT_READY ) {
                    break;
                }

                SDL_Delay( kInputWaitMilliseconds );
            }
        }

        // Closing it tells the program that nothing follows.
        SDL_CloseIO( stream );
    }

    // Reads until the program closes its output, or is ended. Lines are told as soon as they are whole.
    static auto ReadLines( SDL_Process *process, const ProgramListener &listener, std::string &printed ) -> void {
        auto *stream{ SDL_GetProcessOutput( process ) };
        std::array<char, 4096> block{};
        core::usize told{};

        const auto tell{ [&]( const core::usize end ) {
            std::string_view line{ printed.data() + told, end - told };

            if ( line.ends_with( '\r' ) ) {
                line.remove_suffix( 1 );
            }

            if ( listener.mOnLine ) {
                listener.mOnLine( line );
            }

            told = end + 1;
        } };

        while ( stream ) {
            if ( listener.mIsStopped && listener.mIsStopped() ) {
                SDL_KillProcess( process, true );
                break;
            }

            const auto size{ SDL_ReadIO( stream, block.data(), block.size() ) };

            if ( size == 0 ) {
                if ( SDL_GetIOStatus( stream ) != SDL_IO_STATUS_NOT_READY ) {
                    break;
                }

                SDL_Delay( kOutputWaitMilliseconds );
                continue;
            }

            printed.append( block.data(), size );

            for ( auto end{ printed.find( '\n', told ) }; end != std::string::npos; end = printed.find( '\n', told ) ) {
                tell( end );
            }
        }

        if ( told < printed.size() ) {
            tell( printed.size() );
        }
    }

    auto StartProgram( const ProgramCall &call ) -> bool {
        // Letting go of it doesn't end it.
        const ProcessHandle process{ StartProcess( call, nullptr, false ), &SDL_DestroyProcess };
        return process != nullptr;
    }

    auto RunProgram( const ProgramCall &call ) -> ProgramResult {
        return RunProgram( call, {} );
    }

    auto RunProgram( const ProgramCall &call, const ProgramListener &listener ) -> ProgramResult {
        EnvironmentHandle environment{ nullptr, &SDL_DestroyEnvironment };

        if ( !call.mVariables.empty() ) {
            environment.reset( SDL_CreateEnvironment( true ) );

            for ( const auto &[name, value]: call.mVariables ) {
                ( void )SDL_SetEnvironmentVariable( environment.get(), name.c_str(), value.c_str(), true );
            }
        }

        const ProcessHandle process{ StartProcess( call, environment.get() ), &SDL_DestroyProcess };

        if ( !process ) {
            return { .mOutput = SDL_GetError() };
        }

        ProgramResult result{ .mIsStarted = true };

#if defined( _WIN32 )
        // SDL doesn't tell how a background process ended.
        const auto id{ static_cast<DWORD>( SDL_GetNumberProperty( SDL_GetProcessProperties( process.get() ), SDL_PROP_PROCESS_PID_NUMBER, 0 ) ) };
        const eastl::unique_ptr<void, decltype( &CloseHandle )> handle{ OpenProcess( PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id ), &CloseHandle };
#endif

        if ( !call.mInput.empty() ) {
            WriteInput( process.get(), call.mInput );
        }

        if ( listener.mOnLine || listener.mIsStopped ) {
            ReadLines( process.get(), listener, result.mOutput );
            SDL_WaitProcess( process.get(), true, &result.mExitCode );

#if defined( _WIN32 )
            // Its output may end a moment before it does.
            DWORD ended{ EXIT_FAILURE };
            const eastl::unique_ptr<void, decltype( &CloseHandle )> wait{ OpenProcess( SYNCHRONIZE, FALSE, id ), &CloseHandle };

            if ( wait ) {
                WaitForSingleObject( wait.get(), INFINITE );
            }

            result.mExitCode = handle && GetExitCodeProcess( handle.get(), &ended ) ? static_cast<int>( ended ) : EXIT_FAILURE;
#endif
            return result;
        }

        core::usize size{};
        const eastl::unique_ptr<void, decltype( &SDL_free )> printed{ SDL_ReadProcess( process.get(), &size, &result.mExitCode ), &SDL_free };

        if ( printed ) {
            result.mOutput.assign( static_cast<const char *>( printed.get() ), size );
        }

#if defined( _WIN32 )
        DWORD code{ EXIT_FAILURE };
        result.mExitCode = handle && GetExitCodeProcess( handle.get(), &code ) ? static_cast<int>( code ) : EXIT_FAILURE;
#endif

        if ( !printed && result.mExitCode == 0 ) {
            result.mExitCode = EXIT_FAILURE;
        }

        return result;
    }

}// namespace mikoto::platform
