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

#ifndef MIKOTO_RENDERER_CORE_FRAME_GRAPH_TASK_RECORDER_HH
#define MIKOTO_RENDERER_CORE_FRAME_GRAPH_TASK_RECORDER_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphBatches.hh>
#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    class FGScheduler;

    /**
     * Owns the command lists and the timeline of every queue a frame graph records on.
     * Each frame hands out a queue's lists in batch order, starting from its first one,
     * so a batch reuses the same list every frame. A queue's timeline is signaled only
     * by that queue's batches, in submission order; waits come from batch edges.
     */
    class FGTaskRecorder final {
    public:
        explicit FGTaskRecorder( rhi::IGpuDevice *device );

        /** Gives every batch of @p schedule its command list, and a timeline value to the batches others wait for. */
        auto Assign( FGSchedule &schedule ) -> void;

        /** Queues the recorded batches with their waits and signals. The last graphics batch also signals @p frameValue on @p frameFence. */
        auto Submit( const FGSchedule &schedule, FGScheduler &scheduler, rhi::FenceHandle frameFence, core::u64 frameValue ) -> void;

        MKT_NODISCARD static auto GetQueueName( rhi::QueueType queue ) -> core::cstr;

    private:
        // [Internal types]
        struct QueueRecording {
            // Reused across frames; mAcquired of them are handed out this frame.
            eastl::vector<rhi::CommandListHandle> mCommands{};
            core::u32 mAcquired{};

            rhi::FenceHandle mTimeline{};
            core::u64 mValue{};
        };

        static constexpr core::usize kQueueTypeCount{ 6 };

    private:
        // [Internal usage]
        MKT_NODISCARD auto GetQueue( rhi::QueueType queue ) -> QueueRecording &;
        MKT_NODISCARD auto GetTimeline( rhi::QueueType queue ) -> rhi::FenceHandle;
        MKT_NODISCARD auto GetCommands( rhi::QueueType queue, core::u32 ordinal ) -> rhi::CommandListHandle;

    private:
        rhi::IGpuDevice *mDevice{};
        eastl::array<QueueRecording, kQueueTypeCount> mQueues{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_TASK_RECORDER_HH
