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

#ifndef MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_REPORT_HH
#define MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_REPORT_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <nlohmann/json_fwd.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphSnapshot.hh>
#include <Renderer/Rhi/CommandList.hh>

namespace mikoto::renderer {
    class FrameGraph;
}// namespace mikoto::renderer

namespace mikoto::editor {

    /** What a pass cost, in milliseconds. Those of the graphics card are smoothed. */
    struct FrameGraphPassNumbers {
        core::f64 mGpu{};

        // To record it.
        core::f64 mCpu{};
        core::f64 mCpuLeast{};
        core::f64 mCpuMost{};
        core::u64 mRunCount{}; /**< Since the graph was made. */

        renderer::rhi::CommandListStatistics mCommands{};
    };

    /** Something the frame could do without. */
    struct FrameGraphProblem {
        enum class Kind : core::u8 {
            eWaiting,
            eNoWork,
            eUnread,
            eMemory,
            eLeftOut,
            eCount,
        };

        Kind mKind{};
        eastl::string mTitle{};
        eastl::string mText{};
        eastl::string mGain{};
        eastl::optional<core::u32> mPass{};
    };

    /** One frame of a graph with all that is known about it. */
    struct FrameGraphReport {
        eastl::string mView{};
        eastl::string mScene{};
        eastl::string mDevice{};
        eastl::string mGraphicsApi{};
        eastl::string mDriver{};

        core::f64 mMilliseconds{};
        renderer::FrameGraphSnapshot mGraph{};
        eastl::vector<FrameGraphPassNumbers> mNumbers{}; /**< One for each pass. */
        eastl::vector<FrameGraphProblem> mProblems{};
    };

    MKT_NODISCARD auto FindFrameGraphPass( const renderer::FrameGraphSnapshot &graph, eastl::string_view name ) -> eastl::optional<core::u32>;

    /** The first resource of each storage: every write to an image or a buffer makes another one. */
    MKT_NODISCARD auto GetFrameGraphStorages( const renderer::FrameGraphSnapshot &graph ) -> eastl::vector<core::u32>;

    /** What is known about a pass without asking the graphics card. */
    auto ReadPassStatistics( const renderer::FrameGraph &graph, eastl::string_view name, FrameGraphPassNumbers &numbers ) -> void;

    /** Only what the last frame shows, no guesses. @p numbers has one entry for each pass. */
    MKT_NODISCARD auto FindFrameGraphProblems( const renderer::FrameGraphSnapshot &graph, const eastl::vector<FrameGraphPassNumbers> &numbers ) -> eastl::vector<FrameGraphProblem>;

    /** All of it. Passes and resources refer to each other by their places in the lists. */
    MKT_NODISCARD auto DescribeFrameGraph( const FrameGraphReport &report ) -> nlohmann::json;

    /** For tools: the steps with the names of their passes, the memory, the largest images and the problems. */
    MKT_NODISCARD auto SummarizeFrameGraph( const renderer::FrameGraphSnapshot &graph, const eastl::vector<FrameGraphProblem> &problems ) -> nlohmann::json;

    /** For tools: one pass, what it uses, and the names of the passes that this comes from and goes to. */
    MKT_NODISCARD auto DescribeFrameGraphPass( const renderer::FrameGraphSnapshot &graph, core::u32 pass ) -> nlohmann::json;

    /** The names of the stages in FGSnapshotPass::mReadStages, separated by commas. */
    MKT_NODISCARD auto DescribeStages( core::u32 stages ) -> eastl::string;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_DIAGNOSTICS_FRAME_GRAPH_REPORT_HH
