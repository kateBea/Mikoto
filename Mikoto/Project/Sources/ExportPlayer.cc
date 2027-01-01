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
#include <string>

#include <Core/Profiler.hh>

#include <Project/ExportPlayer.hh>

namespace mikoto::project {

    namespace fs = std::filesystem;

    static constexpr int kDeepestPlayer{ 3 };
    static constexpr core::cstr kShaders{ "Shaders/slang" };

    auto ExportPlayer::IsValid() const -> bool {
        return !mProgram.empty();
    }

    static auto GetPlayerName( const ExportSystem system ) -> core::cstr {
        switch ( system ) {
            case ExportSystem::eWindows:
                return "MikotoRuntime.exe";
            case ExportSystem::eAndroid:
                return "libmain.so";
            default:
                return "MikotoRuntime";
        }
    }

    static auto FindIn( const fs::path &folder, const ExportSystem system ) -> ExportPlayer {
        std::error_code error{};
        const auto program{ folder / GetPlayerName( system ) };
        const auto resources{ folder / "Resources" };
        const bool isPlayer{ fs::is_regular_file( program, error ) && fs::is_directory( resources / kShaders, error ) };
        return isPlayer ? ExportPlayer{ .mProgram = program, .mResources = resources } : ExportPlayer{};
    }

    auto FindExportPlayer( const fs::path &folder, const ExportSystem system ) -> ExportPlayer {
        MKT_BEGIN_PROFILER();

        if ( folder.empty() ) {
            return {};
        }

        if ( auto found{ FindIn( folder, system ) }; found.IsValid() ) {
            return found;
        }

        std::error_code error{};

        for ( auto it{ fs::recursive_directory_iterator{ folder, fs::directory_options::skip_permission_denied, error } }; it != fs::recursive_directory_iterator{}; it.increment( error ) ) {
            if ( error ) {
                break;
            }

            if ( !it->is_directory( error ) ) {
                continue;
            }

            if ( auto found{ FindIn( it->path(), system ) }; found.IsValid() ) {
                return found;
            }

            if ( it.depth() + 1 >= kDeepestPlayer || it->path().filename() == "Resources" ) {
                it.disable_recursion_pending();
            }
        }

        return {};
    }

    auto FindNearPlayer( const ExportPlayer &own, const ExportSystem system ) -> ExportPlayer {
        if ( !own.IsValid() || system != ExportSystem::eAndroid ) {
            return {};
        }

        // "Player" and "Player-Android" in a release; "build/windows-release/Mikoto-Runtime" and "build/android-release/Mikoto-Runtime" here.
        const auto folder{ own.mProgram.parent_path() };
        std::error_code error{};

        for ( const auto &place: { folder.parent_path() / "Player-Android", folder.parent_path().parent_path() / "android-release" / folder.filename() } ) {
            if ( auto player{ fs::is_directory( place, error ) ? FindIn( place, system ) : ExportPlayer{} }; player.IsValid() ) {
                return player;
            }
        }

        return {};
    }

    static auto ReadText( const fs::path &file ) -> std::string {
        std::ifstream stream{ file, std::ios::binary };
        std::string text{ std::istreambuf_iterator<char>{ stream }, {} };
        std::erase( text, '\r' );
        return text;
    }

    auto IsSameEngine( const fs::path &resources, const fs::path &others ) -> bool {
        MKT_BEGIN_PROFILER();

        std::error_code error{};
        const auto folder{ resources / kShaders };
        const fs::recursive_directory_iterator files{ folder, error };

        return !error && std::all_of( fs::begin( files ), fs::end( files ), [&]( const fs::directory_entry &entry ) {
            const auto other{ others / kShaders / entry.path().lexically_relative( folder ) };
            return !entry.is_regular_file() || ( fs::is_regular_file( other ) && ReadText( entry.path() ) == ReadText( other ) );
        } );
    }
}// namespace mikoto::project
