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

#ifndef MIKOTO_PROJECT_EXPORT_PLAYER_HH
#define MIKOTO_PROJECT_EXPORT_PLAYER_HH

#include <filesystem>

#include <Core/Core.hh>

#include <Project/ExportSettings.hh>

namespace mikoto::project {

    /**
     * A finished MikotoRuntime, which a game is made with: the program, and Resources and Licenses beside it. Nothing is
     * compiled for another system, so its player comes from a release of Mikoto or from a computer that has it. The
     * program of phones is a library, and classes.dex beside it is what they start ( CMake/Android.cmake ).
     */
    struct ExportPlayer {
        std::filesystem::path mProgram{};
        std::filesystem::path mResources{};

        MKT_NODISCARD auto IsValid() const -> bool;
    };

    /**
     * Looks for the player of a system in a folder and the ones in it, such as an unpacked release.
     * @return An invalid one if there is none.
     */
    MKT_NODISCARD auto FindExportPlayer( const std::filesystem::path &folder, ExportSystem system ) -> ExportPlayer;

    /**
     * Looks for the player of another system near the own one: where a release has it, and where it is when both were
     * built here.
     */
    MKT_NODISCARD auto FindNearPlayer( const ExportPlayer &own, ExportSystem system ) -> ExportPlayer;

    /**
     * Whether two copies of the engine draw with the same shaders. Those change with nearly every version, and a game's
     * files are made for one version. Lines of text may end differently.
     */
    MKT_NODISCARD auto IsSameEngine( const std::filesystem::path &resources, const std::filesystem::path &others ) -> bool;
}// namespace mikoto::project

#endif// MIKOTO_PROJECT_EXPORT_PLAYER_HH
