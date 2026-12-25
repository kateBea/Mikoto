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

#ifndef MIKOTO_RENDERER_RHI_COMMAND_QUEUE_HH
#define MIKOTO_RENDERER_RHI_COMMAND_QUEUE_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Resource.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Rhi/Fence.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Rhi/QueryPool.hh>
#include <Renderer/Rhi/SwapChain.hh>
#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/DeviceObject.hh>

namespace mikoto::renderer::rhi {

    /**
     * A fence value used to synchronize queue submission.
     */
    struct SignalInfo {
        core::u64 mSignalValue{};
        FenceHandle mSignalFence{};
    };

    /**
     * Batch of command lists and queue-level fence waits/signals.
     * The queue takes its own references to the command lists and fences.
     */
    struct SubmitInfo {
        eastl::fixed_vector<CommandListHandle, 5> mCommands{};

        eastl::fixed_vector<SignalInfo, 5> mWaits{};
        eastl::fixed_vector<SignalInfo, 5> mSignals{};

        /** Swap chains whose image this work waits for, and those that may show it afterwards. */
        eastl::fixed_vector<SwapChainHandle, 2> mAcquireWaits{};
        eastl::fixed_vector<SwapChainHandle, 2> mPresentSignals{};

        /**
         * This work may not start before the swap chain's current image is free.
         * Once per acquired image, on the first submission that touches it.
         *
         * @param swapChain Swap chain with an acquired image.
         * @returns This submission.
         */
        auto AddAcquireWait(SwapChainHandle swapChain) -> SubmitInfo&;

        /**
         * The swap chain may show its current image once this work is done.
         * Once per acquired image, on the last submission that touches it.
         *
         * @param swapChain Swap chain with an acquired image.
         * @returns This submission.
         */
        auto AddPresentSignal(SwapChainHandle swapChain) -> SubmitInfo&;

        auto AddCommandList(CommandListHandle cmd) -> SubmitInfo&;

        /** Holds the work back until the fence reaches the value. */
        auto AddWait(FenceHandle fence, core::u64 value) -> SubmitInfo&;

        /** Sets the fence to the value when the work is done. */
        auto AddSignal(FenceHandle fence, core::u64 value) -> SubmitInfo&;

        auto AddCommandLists(eastl::span<CommandListHandle> commands) -> SubmitInfo&;

        auto AddWaits(eastl::span<SignalInfo> signals) -> SubmitInfo&;

        auto AddSignals(eastl::span<SignalInfo> signals) -> SubmitInfo&;
    };

    /**
     * Queue that executes submitted command lists.
     *
     * Queue waits and signals are encoded in @ref SubmitInfo. They are GPU-side
     * dependencies; use @ref IFence directly for host-side synchronization.
     */
    class IQueue : public DeviceObject {
    public:
        using DeviceObject::Initialize;

        /**
         * Submits command lists and their GPU-side fence dependencies.
         * The queue keeps the command lists and fences until the graphics card is done with
         * them, so the caller may let go of its own right after this call.
         */
        virtual auto ExecuteCommandLists( const SubmitInfo& submitInfo ) -> void = 0;

        /**
         * Returns the queue family represented by this queue.
         */
        MKT_NODISCARD virtual auto GetType() const -> QueueType = 0;

        /**
         * Returns the operations supported by this queue.
         */
        MKT_NODISCARD virtual auto GetOpSupportFlags() const -> QueueOpSupportFlags = 0;

        /**
         * Returns how many submissions the graphics card has not finished, as far as the queue knows.
         */
        MKT_NODISCARD virtual auto GetPendingSubmissionCount() const -> core::usize = 0;

        /**
         * Reads the queue's clock next to the CPU's. Invalid where the clock isn't known, or not yet.
         */
        MKT_NODISCARD virtual auto GetTimestampCalibration() const -> TimestampCalibration = 0;

        /**
         * Destroys the queue.
         */
        ~IQueue() override = default;
    };

    using QueueHandle = core::Ref<IQueue>;
}

#endif// MIKOTO_RENDERER_RHI_COMMAND_QUEUE_HH

