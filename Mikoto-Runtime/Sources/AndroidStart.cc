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

#include <Core/Platform.hh>

#if defined( MIKOTO_PLATFORM_ANDROID )

#include <cstdlib>
#include <memory>

#include <SDL3/SDL.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Application/AndroidStart.hh>
#include <Application/GamePack.hh>

namespace mikoto::runtime {

    namespace fs = std::filesystem;

    // Saves and settings stay when a new version replaces the game's folder.
    static constexpr const char *kGameFolder{ "game" };
    static constexpr const char *kUserFolder{ "user" };

    auto PrepareAndroid() -> fs::path {
        const auto *storage{ SDL_GetAndroidInternalStoragePath() };
        const auto *cache{ SDL_GetAndroidCachePath() };

        if ( !storage || !cache ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The phone gives the game no place for its files: {}", SDL_GetError() ) );
        }

        const auto game{ fs::path{ storage } / kGameFolder };
        const auto user{ fs::path{ storage } / kUserFolder };

        // A name without a folder is a file inside the app.
        const std::unique_ptr<SDL_IOStream, decltype( &SDL_CloseIO )> pack{ SDL_IOFromFile( kAndroidPack, "rb" ), &SDL_CloseIO };

        if ( !pack ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "There is no game in this app: {}", SDL_GetError() ) );
        }

        UnpackGame( [&pack]( void *data, const core::usize size ) { return SDL_ReadIO( pack.get(), data, size ); }, game );

        // What the engine finds folders by on Linux.
        fs::create_directories( user );
        setenv( "HOME", user.c_str(), 1 );
        setenv( "XDG_CACHE_HOME", cache, 1 );
        setenv( "TMPDIR", cache, 1 );

        return game;
    }

    auto SetOrientation( const project::ExportOrientation orientation ) -> void {
        static constexpr const char *kLandscape{ "LandscapeLeft LandscapeRight" };
        static constexpr const char *kPortrait{ "Portrait PortraitUpsideDown" };
        static constexpr const char *kBoth{ "LandscapeLeft LandscapeRight Portrait PortraitUpsideDown" };

        // SDL's activity would let the window decide otherwise, whatever the app's manifest says.
        SDL_SetHint( SDL_HINT_ORIENTATIONS, orientation == project::ExportOrientation::eBoth ? kBoth : orientation == project::ExportOrientation::ePortrait ? kPortrait : kLandscape );
    }
}// namespace mikoto::runtime

#endif// defined( MIKOTO_PLATFORM_ANDROID )
