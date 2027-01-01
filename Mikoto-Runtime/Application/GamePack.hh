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

#ifndef MIKOTO_RUNTIME_GAME_PACK_HH
#define MIKOTO_RUNTIME_GAME_PACK_HH

#include <filesystem>
#include <functional>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::runtime {

    /** Reads on, and says how many bytes it got. Fewer than asked for means the end. */
    using PackReader = std::function<core::usize( void *data, core::usize size )>;

    /**
     * Puts all files of a folder into one, for a phone: it keeps what a game brings along inside its package, where the
     * engine can't open files. The pack is unpacked when the game is first started.
     */
    auto WriteGamePack( const std::filesystem::path &folder, const std::filesystem::path &file ) -> void;

    /**
     * Unpacks a game into a folder, unless this very pack is there already. What another one left there goes.
     * Throws if the pack is damaged or can't be written; the folder is as before then, or missing.
     * @return Whether there was something to do.
     */
    auto UnpackGame( const PackReader &read, const std::filesystem::path &folder ) -> bool;
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_GAME_PACK_HH
