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

#ifndef MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_SAVER_HH
#define MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_SAVER_HH

#include <chrono>
#include <future>

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Diagnostics/FrameGraphPictures.hh>
#include <Diagnostics/FrameGraphReport.hh>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /**
     * Saves a frame graph as a web page: one file with everything in it, for any browser.
     *
     * Its pictures are taken over the next frames, as many at a time as fit, and the file is written on another thread.
     */
    class FrameGraphSaver final {
    public:
        /** @p graph is the one that @p report describes. */
        auto Start( FrameGraphReport report, const graphics::FrameGraph *graph, const filesystem::Path &path ) -> void;

        /** In every frame. True while it takes pictures: only one can look at a graph at a time. */
        auto Update() -> bool;

        MKT_NODISCARD auto IsBusy() const -> bool;

    private:
        // [Internal types]

        /** An image as its pass left it. */
        struct Tile {
            core::u32 mResource{}; /**< its place in the graph */
            core::uint2 mOffset{};
            core::uint2 mSize{}; /**< Zero until the picture was taken. */
            eastl::vector<core::u8> mPixels{};
        };

    private:
        // [Internal usage]
        auto BeginRound() -> void;
        auto Cut( eastl::span<const core::u8> sheet ) -> void;
        auto Write() -> void;

        /** Those that are taken together. */
        MKT_NODISCARD auto GetRound() -> eastl::span<Tile>;

    private:
        FrameGraphReport mReport{};
        const graphics::FrameGraph *mGraph{}; /**< Only to compare with: it may be gone already. */
        filesystem::Path mPath{};
        eastl::string mTemplate{};

        eastl::unique_ptr<FrameGraphPictures> mPictures{};
        eastl::vector<Tile> mTiles{};
        core::usize mFirst{}; /**< of this round */
        bool mIsCopying{};
        std::chrono::steady_clock::time_point mStart{}; /**< Of what it waits for. */

        std::future<bool> mWriting{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_SAVER_HH
