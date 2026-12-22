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

#ifndef MIKOTO_RENDERER_FRAME_GRAPH_SCHEDULER_HH
#define MIKOTO_RENDERER_FRAME_GRAPH_SCHEDULER_HH

#include <mutex>

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/CommandQueue.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    /**
     * Orders a frame's batch submissions across queues and hands them to the render
     * context. Batches arrive in recording order; Execute() submits them so every
     * wait follows the submission that signals it. Resource state and queue ownership
     * belong to the graph; this class only orders submissions.
     */
    class FGScheduler final {
    public:
        explicit FGScheduler( rhi::IGpuDevice *device );

        /** Retains a closed batch with its waits and signals until Execute(). Thread-safe. */
        auto Push( rhi::QueueType queue, const rhi::SubmitInfo &info ) -> void;

        /**
         * Submits every pushed batch, producers before consumers. Waits on values no
         * pushed batch signals remain external GPU dependencies. Call on the graph owner
         * after its recording has finished pushing.
         */
        auto Execute() -> void;

    private:
        // [Internal types]
        struct Submission {
            rhi::QueueType mQueueType{ rhi::QueueType::eInvalid };
            rhi::IQueue *mQueue{};
            rhi::SubmitInfo mInfo{};
        };

    private:
        // [Internal usage]
        auto Validate( const Submission &submission ) const -> void;

        // Topological order of mSubmissions by their fence values. Adds a GPU wait where
        // one timeline's consecutive values are signaled from different queues.
        MKT_NODISCARD auto GetExecutionOrder() -> eastl::vector<core::usize>;

    private:
        rhi::IGpuDevice *mDevice{};

        std::mutex mMutex{};
        eastl::vector<Submission> mSubmissions{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FRAME_GRAPH_SCHEDULER_HH
