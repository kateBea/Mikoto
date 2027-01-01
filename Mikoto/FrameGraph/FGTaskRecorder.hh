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

#ifndef MIKOTO_FRAME_GRAPH_FG_TASK_RECORDER_HH
#define MIKOTO_FRAME_GRAPH_FG_TASK_RECORDER_HH

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FGPlanner.hh>
#include <FrameGraph/FGTypes.hh>

#include <Rhi/CommandList.hh>
#include <Rhi/CommandQueue.hh>
#include <Rhi/GpuDevice.hh>
#include <Rhi/Types.hh>

namespace mikoto::graphics {

    struct FGFrameContext;

    /** Takes recorded command lists for a queue, and hands them to it in the order of the calls. */
    using FGSubmitCallback = eastl::function<void( rhi::SubmitInfo &&, rhi::QueueType )>;

    /** What the last frame recorded. */
    struct FGRecordingStatistics {
        rhi::CommandListStatistics mCommands{};
        core::u32 mPassCount{};

        /**
         * Changes between draws, dispatches and copies on the graphics queue.
         * Each one is a subchannel switch: the GPU drains the queue before the new kind of work.
         */
        core::u32 mWorkloadSwitchCount{};
    };

    /**
     * Records a frame's plan and submits it. Owns the command lists and fences.
     *
     * Graphics records the order of passes, and every batch on another queue takes its resources at its start and returns
     * them at its end. Ownership crosses queues with the RHI's Release/AcquireResource pairs:
     * https://docs.vulkan.org/spec/latest/chapters/synchronization.html#synchronization-queue-transfers
     */
    class FGTaskRecorder final {
    public:
        explicit FGTaskRecorder( rhi::IGpuDevice *device, FrameGraphFlags flags, FGSubmitCallback submit );

        auto Record( const FGFramePlan &plan, const FGFrameContext &frame ) -> void;

        /** Returns the frame's number among those submitted here ( GetCompletedFrame ). */
        auto Submit( const FGFramePlan &plan ) -> core::u64;

        /** The newest submitted frame that the GPU Device finished. */
        MKT_NODISCARD auto GetCompletedFrame() const -> core::u64;

        MKT_NODISCARD auto GetStatistics() const -> FGRecordingStatistics;

    private:
        // [Internal types]

        // The command lists and the timeline of a queue. Each frame hands out the lists in batch order, starting from the
        // first one, so a batch reuses the same list every frame. Only the queue's own batches signal the timeline.
        struct QueueRecording {
            eastl::vector<rhi::CommandListHandle> mCommands{};
            core::u32 mAcquired{}; /**< In this frame. */

            rhi::FenceHandle mTimeline{};
            core::u64 mValue{};
        };

        // A batch of the plan: its command list, and the value it signals on its queue's timeline ( zero when nothing waits for it ).
        struct BatchRecording {
            rhi::CommandListHandle mCommands{};
            core::u64 mSignal{};
        };

        static constexpr core::usize kQueueTypeCount{ 6 };

    private:
        // [Internal usage]

        /** Gives every batch its command list, and a timeline value to the batches others wait for. */
        auto AssignCommands( const FGSchedule &schedule ) -> void;

        /** Returns the kind of work it recorded. */
        auto RecordPass( const FGFramePlan &plan, const FGFrameContext &frame, core::u32 index ) -> FGWorkload;
        auto RecordBarriers( const FGFramePlan &plan, const FGFrameContext &frame, core::u32 index, rhi::ICommandList &commands ) -> void;

        // Moves the resources of a batch on another queue to it, and back.
        auto EnterBatch( const FGFramePlan &plan, const FGFrameContext &frame, core::u32 batch, rhi::ICommandList &graphics ) -> void;
        auto LeaveBatch( const FGFramePlan &plan, const FGFrameContext &frame, core::u32 batch, rhi::ICommandList &graphics ) -> void;

        /** Lets the observer see what a pass wrote. */
        static auto ShowWrites( const FGPass &pass, const FGFrameContext &frame, rhi::ICommandList &commands ) -> void;

        auto BindResources( const FGFrameContext &frame, rhi::ICommandList &commands ) -> void;
        auto SubmitBatch( const FGFramePlan &plan, core::u32 index ) -> void;

        MKT_NODISCARD auto GetQueue( rhi::QueueType queue ) -> QueueRecording &;
        MKT_NODISCARD auto GetTimeline( rhi::QueueType queue ) -> rhi::FenceHandle;
        MKT_NODISCARD auto GetCommands( rhi::QueueType queue, core::u32 ordinal ) -> rhi::CommandListHandle;

    private:
        rhi::IGpuDevice *mDevice{};
        FrameGraphFlags mFlags{};
        FGSubmitCallback mSubmit{};

        eastl::array<QueueRecording, kQueueTypeCount> mQueues{};
        eastl::vector<BatchRecording> mBatches{};

        // Completion of every batch of a submitted frame.
        rhi::FenceHandle mFrameFence{};
        core::u64 mFrameValue{};

        FGRecordingStatistics mStatistics{};
    };
}// namespace mikoto::graphics

#endif// MIKOTO_FRAME_GRAPH_FG_TASK_RECORDER_HH
