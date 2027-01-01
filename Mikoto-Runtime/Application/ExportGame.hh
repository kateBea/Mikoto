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

#ifndef MIKOTO_RUNTIME_EXPORT_GAME_HH
#define MIKOTO_RUNTIME_EXPORT_GAME_HH

#include <filesystem>

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>

#include <Project/ExportPlayer.hh>
#include <Project/ExportProgress.hh>
#include <Project/Project.hh>

#include <Application/GameStart.hh>

namespace mikoto::runtime {

    /** The password of the key that a game for Android is signed with ( project::ExportSettings::mAndroidKey ) is in this variable of the environment. */
    inline constexpr core::cstr kAndroidPasswordVariable{ "MIKOTO_ANDROID_KEY_PASSWORD" };

    /** What the command line says about an export; the project says the rest ( project::ExportSettings ). */
    struct ExportRequest {
        eastl::vector<project::ExportSystem> mSystems{}; /**< empty for the project's */
        std::filesystem::path mFolder{};                 /**< empty for the project's */

        /** The player of this system is the one that runs. Of another, a folder that has one. */
        project::ExportPlayer mPlayer{};
        eastl::array<std::filesystem::path, project::kExportSystemCount> mPlayerFolders{};

        core::u16 mPort{ multiplayer::kDefaultNetworkPort }; /**< of a server or a host */
    };

    /**
     * Makes the project into a game for each system, as it says:
     *
     * @code{.unparsed}
     *   Onikiri-0.1.0-windows/       Onikiri.exe, Game/, Resources/, Licenses/, game.yaml
     *   Onikiri-0.1.0-windows.zip    the same, in a folder Onikiri
     *   Onikiri-0.1.0-linux.tar.gz
     *   Onikiri-0.1.0-android.apk    what a phone installs; it has no folder beside it
     * @endcode
     *
     * A game that was made before is replaced once the new one is complete.
     * Throws with everything that is wrong with the project; what the game can live with is printed.
     */
    auto ExportGame( const project::Project &project, const ExportRequest &request, const project::ExportListener &listener ) -> void;
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_EXPORT_GAME_HH
