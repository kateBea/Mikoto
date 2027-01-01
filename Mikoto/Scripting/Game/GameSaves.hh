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

#ifndef MIKOTO_SCRIPTING_GAME_GAME_SAVES_HH
#define MIKOTO_SCRIPTING_GAME_GAME_SAVES_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer {
    class ISceneRenderer;
}

namespace mikoto::scripting {

    /**
     * A player's saved games: one JSON file for each slot, and a picture beside it where the game took one, in
     * the player's folder ( GameSettings::GetUserFolder ). The editor keeps its own, so playing there never
     * touches a real save.
     *
     * A file is written beside the old one and takes its place at the end, so a game that ends in the middle
     * of it leaves the old save.
     */
    class GameSaves final {
    public:
        /** Letters, digits, spaces and _ - . in the middle: the slot names a file on every system. */
        MKT_NODISCARD static auto IsValidSlot( eastl::string_view slot ) -> bool;

        /** False when the file can't be written; the old save is still there then. */
        MKT_NODISCARD static auto Write( eastl::string_view slot, eastl::string_view text ) -> bool;
        MKT_NODISCARD static auto Read( eastl::string_view slot ) -> eastl::optional<eastl::string>;

        /** Deletes the save with its picture; false when there was none. */
        static auto Delete( eastl::string_view slot ) -> bool;

        MKT_NODISCARD static auto Exists( eastl::string_view slot ) -> bool;

        /** Every slot with a save, the newest first. */
        MKT_NODISCARD static auto GetSlots() -> eastl::vector<eastl::string>;

        /** When it was written, in whole seconds since 1970 ( UTC ); 0 without a save. */
        MKT_NODISCARD static auto GetTime( eastl::string_view slot ) -> core::f64;

        /** Takes a small picture of the next frame for this slot. */
        static auto TakePicture( eastl::string_view slot ) -> void;

        /** Once a frame, before whoever draws the game draws it. */
        static auto CapturePicture( renderer::ISceneRenderer &renderer ) -> void;

        /** The slot's picture, or an empty path. */
        MKT_NODISCARD static auto GetPicture( eastl::string_view slot ) -> filesystem::Path;

        /** Whether the file is a picture of a save. Those change while the game runs, so they aren't assets. */
        MKT_NODISCARD static auto IsPicture( const filesystem::Path &file ) -> bool;

        /** Reads a picture from its file; empty when it can't be read. */
        MKT_NODISCARD static auto LoadPicture( const filesystem::Path &file ) -> renderer::rhi::TextureHandle;
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_GAME_SAVES_HH
