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

#ifndef MIKOTO_RENDERER_CORE_GPU_PROFILE_SUMMARY_HH
#define MIKOTO_RENDERER_CORE_GPU_PROFILE_SUMMARY_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/GpuProfiler.hh>

namespace mikoto::renderer {

    /**
     * How long something took over several frames, in milliseconds. A frame it wasn't in counts
     * as zero, so what runs once and then rests doesn't look expensive.
     */
    struct GpuTiming {
        core::f64 mMedian{};
        core::f64 mSlow{};    /**< Nineteen of twenty frames were faster. */
        core::f64 mWorst{};
        core::u32 mFrames{};  /**< In how many it ran. */
    };

    /** A pass, or a part of one, over several frames. */
    struct GpuPassSummary {
        eastl::string_view mName{};
        GpuTiming mTiming{};
        core::u32 mDepth{};                    /**< Zero for passes; parts follow what they lie in. */
        rhi::CommandListStatistics mCommands{}; /**< Of the newest frame it ran in. */
    };

    /** A step of the pipeline on one queue. */
    struct GpuGroupSummary {
        eastl::string_view mName{};
        GpuQueue mQueue{ GpuQueue::eGraphics };
        GpuTiming mTiming{};
        eastl::vector<GpuPassSummary> mPasses{}; /**< In the order of the frame. */
    };

    /** What several frames cost. */
    struct GpuProfileSummary {
        core::u32 mFrameCount{};

        GpuTiming mFrame{};
        GpuTiming mOverlap{};
        eastl::array<GpuTiming, kGpuQueueCount> mBusy{};

        eastl::vector<GpuGroupSummary> mGroups{}; /**< In the order of the frame. */
    };

    /**
     * Sums captures up by group and pass. One frame says little: the middle of many is what to compare.
     * @param captures Any order; those without passes only count for the frame.
     * @param view Only this view's work; GpuView::kNone takes everything.
     */
    MKT_NODISCARD auto SummarizeGpuProfile( eastl::span<const GpuFrameCapture *const> captures, core::u32 view = GpuView::kNone ) -> GpuProfileSummary;

    /** The profiler's newest captures, at most @p count. */
    MKT_NODISCARD auto GetNewestGpuCaptures( const GpuProfiler &profiler, core::u32 count ) -> eastl::vector<const GpuFrameCapture *>;

    /** The color of a group wherever it is shown. It never changes, however a list is sorted. */
    MKT_NODISCARD auto GetGpuGroupColor( eastl::string_view group ) -> core::float3;

    /** The middle, slow and worst of a list of times. Reorders it. */
    MKT_NODISCARD auto GetGpuTiming( eastl::span<core::f64> milliseconds ) -> GpuTiming;

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_GPU_PROFILE_SUMMARY_HH
