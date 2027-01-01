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

#ifndef MIKOTO_RUNTIME_ANDROID_START_HH
#define MIKOTO_RUNTIME_ANDROID_START_HH

#include <filesystem>

#include <Core/Platform.hh>

#if defined( MIKOTO_PLATFORM_ANDROID )

// The app starts this library, and SDL's part of it calls SDL_main, which main becomes here.
// https://wiki.libsdl.org/SDL3/README-android
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <Project/ExportSettings.hh>

namespace mikoto::runtime {

    /** The file inside the app that holds the game ( GamePack.hh ). */
    inline constexpr const char *kAndroidPack{ "game.pack" };

    /**
     * Unpacks the game if the app is new, and tells the engine where a phone lets it keep files.
     * @return The folder of the game, with its game.yaml and Resources.
     */
    auto PrepareAndroid() -> std::filesystem::path;

    /** How the phone is held, before there is a window. */
    auto SetOrientation( project::ExportOrientation orientation ) -> void;
}// namespace mikoto::runtime

#endif// defined( MIKOTO_PLATFORM_ANDROID )
#endif// MIKOTO_RUNTIME_ANDROID_START_HH
