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

#ifndef MIKOTO_RENDERER_RHI_SUBMITTED_WORK_HH
#define MIKOTO_RENDERER_RHI_SUBMITTED_WORK_HH

#include <mutex>

#include <EASTL/deque.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/CommandQueue.hh>

namespace mikoto::renderer::rhi {

    /**
     * The work a queue was given and hasn't finished.
     *
     * Holds the command lists and fences of every submission until the graphics card is
     * done with it, so callers may let go of theirs right away. Every backend's queue has one.
     */
    class SubmittedWork final {
    public:
        /**
         * Takes a submission the graphics API has accepted.
         * @param value The submission's value on the queue's timeline. Rises with every call.
         * @param submitInfo What was submitted.
         */
        auto Add( core::u64 value, const SubmitInfo &submitInfo ) -> void;

        /** Lets go of everything up to a value on the queue's timeline. Not under the queue's own lock. */
        auto Collect( core::u64 completed ) -> void;

        /** Lets go of everything, when the device is idle or will never answer again. */
        auto Clear() -> void;

        MKT_NODISCARD auto GetCount() const -> core::usize;

    private:
        // [Internal types]
        struct Submission {
            core::u64 mValue{};
            eastl::vector<CommandListHandle> mCommands{};
            eastl::vector<FenceHandle> mFences{};
        };

    private:
        mutable std::mutex mMutex{};
        eastl::deque<Submission> mSubmissions{};
    };

}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_SUBMITTED_WORK_HH
