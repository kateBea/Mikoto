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

#ifndef MIKOTO_SCRIPTING_GAME_GAME_RECORDER_HH
#define MIKOTO_SCRIPTING_GAME_GAME_RECORDER_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <MediaPlayer/Video/VideoRecorder.hh>

#include <Renderer/Rhi/Texture.hh>

namespace mikoto::scripting {

    /**
     * Records what the player sees and hears to an MP4 file: the editor's Game view, or the built
     * game's window. Scripts and the editor start and stop the same recording.
     */
    class GameRecorder final {
    public:
        /** Starts with the next image; a running recording is completed first. Without a video
         * encoder on the GPU it logs why nothing is recorded. */
        static auto Start( const filesystem::Path &file, core::u32 frameRate, mediaplayer::RecordQuality quality ) -> void;

        /** Completes the file. */
        static auto Stop() -> void;

        /** The game's image of this frame, from whoever draws it. */
        static auto Submit( const renderer::rhi::TextureHandle &image ) -> void;

        MKT_NODISCARD static auto IsSupported() -> bool;
        MKT_NODISCARD static auto IsRecording() -> bool;

        /** Seconds recorded so far. */
        MKT_NODISCARD static auto GetTime() -> core::f64;

        /** The file of this recording, or of the last one. */
        MKT_NODISCARD static auto GetFile() -> const filesystem::Path &;
    };
}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_GAME_RECORDER_HH
