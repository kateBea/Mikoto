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


#ifndef MIKOTO_ASSETS_SMOKE_CLIP_HH
#define MIKOTO_ASSETS_SMOKE_CLIP_HH

#include <fstream>

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::asset {

    // base/SmokeVoxels.slang has the same.
    inline constexpr core::u32 kSmokeBrickSide{ 8 };
    inline constexpr core::u32 kSmokeBrickVoxels{ kSmokeBrickSide * kSmokeBrickSide * kSmokeBrickSide };
    inline constexpr core::u32 kMaxSmokeSide{ 256 }; /**< voxels */

    /** What a clip says about itself. */
    struct SmokeClipHeader {
        core::u32 mMagic{};
        core::u32 mVersion{};
        core::uint3 mBricks{}; /**< along each side */
        core::u32 mFrameCount{};
        core::f32 mVoxelSize{}; /**< metres */
        core::f32 mFramesPerSecond{};

        MKT_NODISCARD auto GetBrickCount() const -> core::u32;
        MKT_NODISCARD auto GetSize() const -> core::float3; /**< metres */
    };

    /** The changes since what was decoded before. */
    struct SmokeClipFrame {
        core::u32 mFrame{};
        eastl::vector<core::u32> mBricks{}; /**< which ones changed, in rising order */
        eastl::vector<core::u16> mVoxels{}; /**< kSmokeBrickVoxels for each of them */
        eastl::vector<core::f32> mMaxima{}; /**< of all bricks: no less than any density filtered inside */
    };

    /** Density in the low and heat in the high byte, both 0 to 1 ( PackSmoke in base/SmokeVoxels.slang ). */
    MKT_NODISCARD auto PackSmoke( core::f32 density, core::f32 heat ) -> core::u16;

    /**
     * Smoke that was simulated elsewhere, as a file of frames ( `.mktsmoke` ). A frame holds the bricks that changed
     * since the one before; every kKeyFrameInterval-th holds all that aren't empty, so that playing can start there.
     */
    class SmokeClip final {
    public:
        static constexpr core::cstr kExtension{ ".mktsmoke" };
        static constexpr core::u32 kKeyFrameInterval{ 30 };

        /** Nothing if the file is missing or not a clip. */
        MKT_NODISCARD static auto Open( const filesystem::Path &path ) -> eastl::optional<SmokeClip>;

        /**
         * Goes to a frame, from the last one or from the key frame before it, and tells what differs from the last one.
         * Not for several threads at once.
         * @throws If the file is damaged.
         */
        MKT_NODISCARD auto Decode( core::u32 frame ) -> SmokeClipFrame;

        /** Lets the next Decode return every brick that isn't empty. */
        auto Rewind() -> void;

        MKT_NODISCARD auto GetHeader() const -> const SmokeClipHeader & { return mHeader; }

    private:
        struct Entry {
            core::u64 mOffset{};
            core::u32 mStoredBytes{};
            core::u32 mBytes{};
        };

        auto ReadFrame( core::u32 frame, eastl::vector<bool> &changed ) -> void;

        friend class SmokeClipWriter;

    private:
        filesystem::Path mPath{};
        SmokeClipHeader mHeader{};
        eastl::vector<Entry> mEntries{};

        // What was decoded last.
        eastl::optional<core::u32> mFrame{};
        eastl::vector<core::u16> mVoxels{};
        eastl::vector<core::ubyte> mMaxima{};
        eastl::vector<core::ubyte> mStored{};
        eastl::vector<core::ubyte> mPayload{};
    };

    /** Writes a clip frame by frame. The file is whole after Finish. */
    class SmokeClipWriter final {
    public:
        /** @throws If the file can't be written. */
        SmokeClipWriter( const filesystem::Path &path, const core::uint3 &bricks, core::u32 frameCount, core::f32 voxelSize, core::f32 framesPerSecond );

        /** Density and heat of every voxel, 0 to 1, x fastest, then y; heat may be empty. */
        auto AddFrame( eastl::span<const core::f32> density, eastl::span<const core::f32> heat ) -> void;

        auto Finish() -> void;

    private:
        SmokeClipHeader mHeader{};
        std::ofstream mFile{};
        eastl::vector<SmokeClip::Entry> mEntries{};
        core::u64 mOffset{};
        eastl::vector<core::u16> mVoxels{}; /**< of the frame before, brick by brick */
    };
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_SMOKE_CLIP_HH
