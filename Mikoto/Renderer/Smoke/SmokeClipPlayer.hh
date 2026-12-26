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


#ifndef MIKOTO_RENDERER_SMOKE_SMOKE_CLIP_PLAYER_HH
#define MIKOTO_RENDERER_SMOKE_SMOKE_CLIP_PLAYER_HH

#include <atomic>

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/SmokeClip.hh>

#include <Filesystem/Path.hh>

namespace mikoto::renderer {

    /** Reads a smoke clip on workers, always one frame ahead of the time it is asked for. */
    class SmokeClipPlayer final {
    public:
        explicit SmokeClipPlayer( const filesystem::Path &path );

        /** What to change to get to a time in seconds; null while nothing does. Hand every result on: each builds on the one before. */
        MKT_NODISCARD auto Advance( core::f64 seconds, bool isLooping ) -> eastl::unique_ptr<asset::SmokeClipFrame>;

        /** Lets the next frame bring everything that isn't empty again. */
        auto Rewind() -> void;

        /** Null until the file is open, and if it can't be read. */
        MKT_NODISCARD auto GetHeader() const -> const asset::SmokeClipHeader *;
        MKT_NODISCARD auto HasFailed() const -> bool;
        MKT_NODISCARD auto GetPath() const -> const filesystem::Path & { return mPath; }

    private:
        /** A worker's and the main thread's by turns: whoever sees mIsBusy as its own may touch the rest. */
        struct Reading {
            std::atomic<bool> mIsBusy{};
            std::atomic<bool> mIsOpen{}; /**< from then on the header stays as it is */
            std::atomic<bool> mHasFailed{};
            eastl::optional<asset::SmokeClip> mClip{};
            eastl::unique_ptr<asset::SmokeClipFrame> mFrame{};
        };

        auto Read( core::u32 frame ) -> void;

    private:
        filesystem::Path mPath{};
        eastl::shared_ptr<Reading> mReading{ eastl::make_shared<Reading>() };
        eastl::optional<core::u32> mShown{};
        bool mIsRewinding{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_SMOKE_SMOKE_CLIP_PLAYER_HH
