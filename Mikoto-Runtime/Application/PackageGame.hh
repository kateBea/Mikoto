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

#ifndef MIKOTO_PACKAGE_GAME_HH
#define MIKOTO_PACKAGE_GAME_HH

#include <filesystem>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Assets/TextureCook.hh>

#include <Project/ExportPlayer.hh>
#include <Project/ExportProgress.hh>
#include <Project/Project.hh>

#include <Application/GameStart.hh>

namespace mikoto::runtime {

    /** What of a project goes into a game. */
    struct GameDescription {
        std::filesystem::path mFirstScene{};
        eastl::string mName{}; /**< empty for the project's */
        asset::EncodeQuality mTextureQuality{ asset::EncodeQuality::eBest };
        asset::TextureBlocks mTextureBlocks{ asset::TextureBlocks::eComputer };
        eastl::vector<std::filesystem::path> mLeftOut{}; /**< files and folders that stay at home */
    };

    /**
     * Puts the files of a project into @p folder, which every computer can use alike, and phones with textures of their
     * own: scenes whose paths fit a game, finished textures, and the built scripts. Keeps the project layout under Game/.
     * Throws on unsupported external assets, symbolic links or filesystem errors.
     */
    auto StageGame( const project::Project& project, const GameDescription& description, const std::filesystem::path& folder, const project::ExportListener& listener = {} ) -> void;

    /**
     * Puts a finished player there: its program, native libraries, licenses and engine Resources.
     * @param name What the program is called, without an extension.
     * @return The program.
     */
    auto StagePlayer( const project::ExportPlayer& player, const std::filesystem::path& folder, const eastl::string& name, bool hasWindow ) -> std::filesystem::path;

    /** Of the player only what every game reads: the engine's Resources and the licenses. */
    auto StageEngineFiles( const project::ExportPlayer& player, const std::filesystem::path& folder ) -> void;

    /**
     * Writes game.yaml, which tells the player what to open.
     * @param start What the game does when it is opened.
     * @param orientation How a phone is held for it ( project::GetOrientationName ); empty for computers.
     */
    auto WriteManifest( const std::filesystem::path& folder, const std::filesystem::path& projectFile, const NetworkStart& start, const eastl::string& icon = {},
        const eastl::string& orientation = {} ) -> void;

    /**
     * Stages a standalone game with this program in a new directory, which must not exist or be inside the project or
     * the engine's Resources. A server keeps its console, any other game has only its window.
     */
    auto PackageGame( const project::Project& project, const project::ExportPlayer& player, const std::filesystem::path& destination, const NetworkStart& start,
        const project::ExportListener& listener = {} ) -> void;
}// namespace mikoto::runtime

#endif// MIKOTO_PACKAGE_GAME_HH
