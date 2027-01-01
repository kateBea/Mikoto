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

#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <Core/Platform.hh>

#include <Platform/Program.hh>

#include <Text/LocalizationService.hh>

#include <Application/BackgroundTasks.hh>
#include <Application/PhoneRunner.hh>

namespace mikoto::editor {

    namespace fs = std::filesystem;
    using namespace mikoto::core;

    static constexpr cstr kPhoneTask{ "phone" };

#if defined( MIKOTO_PLATFORM_WINDOWS )
    static constexpr cstr kTool{ "adb.exe" };
    static constexpr char kPathSeparator{ ';' };
#else
    static constexpr cstr kTool{ "adb" };
    static constexpr char kPathSeparator{ ':' };
#endif

    static auto ToUtf8( const fs::path &path ) -> std::string {
        const auto text{ path.u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    static auto GetVariable( const cstr name ) -> std::string {
        const auto *value{ std::getenv( name ) };
        return value ? value : std::string{};
    }

    auto FindPhoneTool() -> fs::path {
        std::vector<fs::path> folders{};

        for ( const auto *variable: { "ANDROID_HOME", "ANDROID_SDK_ROOT" } ) {
            if ( const auto sdk{ GetVariable( variable ) }; !sdk.empty() ) {
                folders.push_back( fs::path{ sdk } / "platform-tools" );
            }
        }

        // Where Android Studio puts them on Windows and on Linux.
        for ( const auto *variable: { "LOCALAPPDATA", "HOME" } ) {
            if ( const auto folder{ GetVariable( variable ) }; !folder.empty() ) {
                folders.push_back( fs::path{ folder } / "Android" / "Sdk" / "platform-tools" );
            }
        }

        std::istringstream path{ GetVariable( "PATH" ) };

        for ( std::string folder{}; std::getline( path, folder, kPathSeparator ); ) {
            folders.emplace_back( folder );
        }

        for ( const auto &folder: folders ) {
            std::error_code error{};

            if ( fs::is_regular_file( folder / kTool, error ) ) {
                return folder / kTool;
            }
        }

        return {};
    }

    // The phones that are ready: "R5CT1234567	device". One that doesn't trust this computer yet is "unauthorized".
    static auto ReadPhones( const std::string &list ) -> std::vector<std::string> {
        static constexpr std::string_view kReady{ "device" };
        std::vector<std::string> phones{};
        std::istringstream lines{ list };

        for ( std::string line{}; std::getline( lines, line ); ) {
            std::istringstream words{ line };
            std::string name{};
            std::string state{};

            if ( words >> name >> state && state == kReady ) {
                phones.push_back( name );
            }
        }

        return phones;
    }

    static auto Explain( const std::string &output ) -> std::string {
        struct Known {
            std::string_view mWords{};
            cstr mKey{};
        };

        static constexpr Known kKnown[]{
            { "INSTALL_FAILED_UPDATE_INCOMPATIBLE", "export_phone_other_key" },
            { "INSTALL_FAILED_VERSION_DOWNGRADE", "export_phone_older" },
            { "INSTALL_FAILED_INSUFFICIENT_STORAGE", "export_phone_full" },
            { "INSTALL_FAILED_USER_RESTRICTED", "export_phone_refused" },
        };

        for ( const auto &[words, key]: kKnown ) {
            if ( output.find( words ) != std::string::npos ) {
                return MKT_LOC( key ).c_str();
            }
        }

        return output;
    }

    auto RunOnPhones( BackgroundTasks &tasks, const fs::path &tool, const fs::path &package, const eastl::string &id, const eastl::string &title ) -> void {
        ( void )tasks.Start( kPhoneTask, title, [program = ToUtf8( tool ), file = ToUtf8( package ), name = std::string{ id.c_str() }]( BackgroundTaskProgress &progress ) -> BackgroundTasks::Finisher {
            const auto run{ [&]( std::vector<std::string> arguments ) {
                arguments.insert( arguments.begin(), program );
                const auto result{ platform::RunProgram( { .mArguments = std::move( arguments ) }, { .mIsStopped = [&progress] { return progress.IsCancelled(); } } ) };

                if ( !result.IsSuccess() && !progress.IsCancelled() ) {
                    throw std::runtime_error{ Explain( result.mOutput ) };
                }

                return result.mOutput;
            } };

            const auto list{ run( { "devices" } ) };
            const auto phones{ ReadPhones( list ) };

            if ( phones.empty() && !progress.IsCancelled() ) {
                throw std::runtime_error{ MKT_LOC( list.find( "unauthorized" ) != std::string::npos ? "export_phone_unauthorized" : "export_phone_none" ).c_str() };
            }

            for ( const auto &phone: phones ) {
                if ( progress.IsCancelled() ) {
                    break;
                }

                progress.Begin( phone.c_str() );
                run( { "-s", phone, "install", "-r", file } );
                run( { "-s", phone, "shell", "am", "start", "-n", name + "/org.libsdl.app.SDLActivity" } );
            }

            return {};
        } );
    }
}// namespace mikoto::editor
