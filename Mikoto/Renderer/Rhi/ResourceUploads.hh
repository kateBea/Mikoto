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

#ifndef MIKOTO_RENDERER_RHI_RESOURCE_UPLOADS_HH
#define MIKOTO_RENDERER_RHI_RESOURCE_UPLOADS_HH

#include <mutex>

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/functional.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/CommandQueue.hh>

namespace mikoto::renderer::rhi {

    class IGpuDevice;

    /**
     * Fills new textures and buffers without making anyone wait for the graphics card.
     *
     * An upload is recorded, submitted and forgotten: its queue keeps the list, and the list what it
     * writes. The next submission of every queue waits for it on the graphics card, so whatever uses the
     * resource finds it filled. Finished lists are used again. The processor waits only when so much is
     * on its way that the memory in between would grow too large.
     *
     * One per device, for the backends whose textures and buffers are filled by command lists.
     * Every function may be called from any thread.
     */
    class ResourceUploads final {
    public:
        explicit ResourceUploads( IGpuDevice &device );

        /**
         * Records an upload and submits it.
         * @param type The queue it runs on.
         * @param name What it is called in captures.
         * @param bytes How much it copies.
         * @param record Fills the open list. What the list copies from may go when this returns.
         */
        auto Submit( QueueType type, eastl::string_view name, core::usize bytes, const eastl::function<void( ICommandList & )> &record ) -> void;

        /** Takes back what the graphics card is done with. Once a frame, and when the device is idle. */
        auto Collect() -> void;

        /** Lets go of everything, before the device's queues go. */
        auto Clear() -> void;

        /**
         * The uploads a queue hasn't waited for yet. A queue asks for each of its submissions, in their
         * order; the answer counts as waited for.
         */
        MKT_NODISCARD auto TakeWaits( QueueType type, const SubmitInfo &submitInfo ) -> eastl::fixed_vector<SignalInfo, 5>;

    private:
        // [Internal types]
        static constexpr core::usize kQueueTypeCount{ static_cast<core::usize>( QueueType::ePresent ) + 1 };

        /** An upload on its way. */
        struct Upload {
            QueueType mType{ QueueType::eInvalid };
            core::u64 mValue{};
            core::usize mBytes{};
            CommandListHandle mCommands{};
        };

        /** The uploads of one queue. */
        struct Timeline {
            FenceHandle mFence{};
            core::u64 mSubmitted{};

            /** By queue: how far each has waited for this one's uploads. */
            eastl::array<core::u64, kQueueTypeCount> mWaited{};

            eastl::vector<CommandListHandle> mIdleLists{};
        };

    private:
        // [Internal usage]
        auto TakeFinished() -> void;
        auto MakeRoom( core::usize bytes ) -> void;
        MKT_NODISCARD auto TakeList( QueueType type ) -> CommandListHandle;

    private:
        IGpuDevice *mDevice{};

        // Held over a whole submission, so that a timeline's values rise in the queue's order.
        std::mutex mSubmitMutex{};

        // What the queues ask while they submit. Always taken last.
        std::mutex mStateMutex{};
        eastl::array<Timeline, kQueueTypeCount> mTimelines{};

        // Oldest first.
        eastl::vector<Upload> mUploads{};
        core::usize mPendingBytes{};
    };
}

#endif// MIKOTO_RENDERER_RHI_RESOURCE_UPLOADS_HH
