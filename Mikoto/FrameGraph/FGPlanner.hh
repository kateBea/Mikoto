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

#ifndef MIKOTO_FRAME_GRAPH_FG_PLANNER_HH
#define MIKOTO_FRAME_GRAPH_FG_PLANNER_HH

#include <EASTL/fixed_vector.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FGCompiler.hh>
#include <FrameGraph/FGResources.hh>
#include <FrameGraph/FGTask.hh>
#include <FrameGraph/FGTypes.hh>

#include <Rhi/CommandList.hh>
#include <Rhi/Types.hh>

namespace mikoto::graphics {

    // =================================================
    // Queues
    // =================================================

    /** How the planner sees one pass of the frame order. */
    struct FGPlanPass {
        /** Queue the pass runs on when it leaves graphics. */
        rhi::QueueType mQueue{ rhi::QueueType::eGraphics };

        bool mExecutes{};

        /** May move off graphics to overlap it (async compute); stays when it cannot. */
        bool mMayLeaveGraphics{};

        /** Must run on mQueue (video decode); never falls back to graphics. */
        bool mMustLeaveGraphics{};

        /** Resources the pass declares or binds, texture views resolved to their storage. */
        eastl::vector<FGResourceHandle> mResources{};

        /** Explicit dependencies on earlier frame-order passes. */
        eastl::vector<core::u32> mDependencies{};

        /** Equal inputs plan equal batches ( FGPlanner keeps the last ones ). */
        auto operator==( const FGPlanPass &other ) const -> bool = default;
    };

    /** Work for one queue, recorded into one command list and submitted once. */
    struct FGBatch {
        rhi::QueueType mQueue{ rhi::QueueType::eGraphics };

        /**
         * Graphics batches record the frame-order passes [mBegin, mEnd). A batch on
         * another queue records mPasses while graphics records that same range: it
         * starts after the graphics batch ending at mBegin and finishes before the
         * graphics batch starting at mEnd.
         */
        core::u32 mBegin{};
        core::u32 mEnd{};
        eastl::vector<core::u32> mPasses{};

        /**
         * Resources of a non-graphics batch. Their ownership enters at its start and
         * returns to graphics at its end.
         */
        eastl::vector<FGResourceHandle> mResources{};

        /** Batches this submission waits for, as indices into FGSchedule::mBatches. */
        eastl::fixed_vector<core::u32, 4> mWaits{};

        /** Of a graphics batch: the batches on other queues that wait for it, so they start after it. */
        eastl::vector<core::u32> mStarts{};
    };

    /** The batches of one frame: graphics batches first, in frame order, then the others. */
    struct FGSchedule {
        eastl::vector<FGBatch> mBatches{};
        core::u32 mGraphicsBatchCount{};

        /** Batch recording each frame-order pass, by index into mBatches. */
        eastl::vector<core::i32> mBatchOfPass{};

        /** Batches and passes placed on @p queue. */
        MKT_NODISCARD auto GetBatchCount( rhi::QueueType queue ) const -> core::u32;
        MKT_NODISCARD auto GetPassCount( rhi::QueueType queue ) const -> core::u32;
    };

    /**
     * Places the frame order on queues and splits it into batches.
     *
     * Graphics records the whole frame order. A pass that leaves graphics joins a
     * window: the passes of one queue that run while graphics records every pass
     * between the window's producer (the last related pass before it) and its
     * consumer (the first related graphics pass after it). Graphics is split at
     * those two cuts, so each window becomes one batch that overlaps the graphics
     * batches in between. Daxa's TaskGraph splits submissions the same way:
     * https://github.com/Ipotrick/Daxa/blob/master/src/utils/impl_task_graph.cpp
     *
     * Passes that must leave graphics (video decode) are placed first. Optional
     * passes (async compute) are placed afterwards, and stay on graphics when they
     * share resources with required work, have no valid window, or would overlap
     * no graphics pass.
     */
    class FGBatchPlanner final {
    public:
        explicit FGBatchPlanner( eastl::span<const FGPlanPass> passes );

        MKT_NODISCARD auto Plan() -> FGSchedule;

    private:
        // [Internal types]
        struct Window {
            rhi::QueueType mQueue{ rhi::QueueType::eGraphics };

            // The window waits for graphics through pass mProducer (-1: frame start) and
            // graphics waits for it before pass mConsumer (the pass count: frame end).
            core::i32 mProducer{ -1 };
            core::u32 mConsumer{};
            core::u32 mFirstPass{};

            eastl::vector<core::u32> mPasses{};
            bool mRequired{};
        };

    private:
        // [Internal usage]

        // Finds related passes and which passes may or must leave graphics.
        auto ClassifyPasses() -> void;
        auto PlaceRequired() -> void;
        auto PlaceOptional() -> void;
        auto DropIdleWindows() -> void;

        // Graphics positions pass @p index must follow and precede, ignoring the members
        // of window @p own. Earlier windows count from their consumer cut, where they
        // return their resources. Later candidates bound windows once they are placed.
        auto FindBounds( core::u32 index, core::i32 own, core::i32 &producer, core::i32 &consumer ) const -> void;

        // Adds @p index to window @p open when that keeps every bound; false otherwise.
        MKT_NODISCARD auto TryJoin( core::u32 index, core::i32 open ) -> bool;
        MKT_NODISCARD auto OpenWindow( core::u32 index ) -> bool;

        // Optional windows end by the last graphics pass. Required work with no later
        // consumer returns at the last graphics pass, or at the frame end after it.
        MKT_NODISCARD auto ClampConsumer( core::u32 index, core::i32 consumer ) const -> core::i32;

        MKT_NODISCARD auto BuildBatches() const -> FGSchedule;

    private:
        eastl::span<const FGPlanPass> mPasses{};
        core::u32 mPassCount{};

        // Passes sharing a resource or an explicit edge with each pass, in frame order.
        eastl::vector<eastl::vector<core::u32>> mRelated{};

        // Passes placed off graphics or still waiting to be placed.
        eastl::vector<bool> mCandidates{};

        // Last executing pass that stays on graphics; -1 when there is none.
        core::i32 mLastGraphics{ -1 };

        eastl::vector<Window> mWindows{};
        eastl::vector<core::i32> mWindowOfPass{};
    };

    // =================================================
    // The plan of a frame
    // =================================================

    /** The barrier group of a pass: the pass that records the barriers of every member and, for that pass, where the group ends. */
    struct FGBarrierGroup {
        core::u32 mFirst{};
        core::u32 mEnd{};
    };

    /** What one frame runs, and how. Made anew each frame, then only read. */
    struct FGFramePlan {
        /** In the order of the execution plan, also those without work. Everything else names a pass by its place here. */
        eastl::vector<FGPass *> mPasses{};

        FGSchedule mSchedule{}; /**< Which queue and which command list. */
        eastl::vector<FGBarrierGroup> mBarrierGroups{};
    };

    /** Decides for one frame on which queue and behind which barriers the compiled passes run. Records nothing. */
    class FGPlanner final {
    public:
        /** Also gives transient textures their memory, and passes their read groups ( FGPass::mReadGroups ). */
        MKT_NODISCARD auto Plan( const FGExecutionPlan &compiled, const FGPassList &passes, FGResources &resources, FGOptimizations optimizations ) -> FGFramePlan;

        /** How often passes went to other queues or batches than in the frame before. */
        MKT_NODISCARD auto GetScheduleCount() const -> core::u64;

    private:
        // [Internal usage]

        // Each of these needs what the one before decided.
        auto PlaceOnQueues( FGFramePlan &plan, const FGExecutionPlan &compiled, const FGResources &resources, FGOptimizations optimizations ) -> void;
        static auto GroupBarriers( FGFramePlan &plan, const FGResources &resources, FGOptimizations optimizations ) -> void;
        static auto PlaceTransients( const FGFramePlan &plan, core::u64 orderVersion, FGResources &resources, FGOptimizations optimizations ) -> void;
        static auto GroupReads( const FGFramePlan &plan, const FGResources &resources, FGOptimizations optimizations ) -> void;

        /** What the batch planner sees of each pass. */
        MKT_NODISCARD static auto DescribePasses( const FGFramePlan &plan, const FGExecutionPlan &compiled, const FGResources &resources,
            FGOptimizations optimizations ) -> eastl::vector<FGPlanPass>;

    private:
        // The last batches and what they were made from: an equal input reuses them.
        eastl::vector<FGPlanPass> mPlannedPasses{};
        FGSchedule mPlannedSchedule{};
        core::u64 mScheduleCount{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_FRAME_GRAPH_FG_PLANNER_HH
