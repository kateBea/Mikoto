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

#ifndef MIKOTO_RENDERER_RHI_RESOURCE_LIFETIMES_HH
#define MIKOTO_RENDERER_RHI_RESOURCE_LIFETIMES_HH

#include <mutex>

#include <EASTL/deque.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer::rhi {

    class DeviceObject;

    /** What waits to be destroyed, and for whom. */
    struct LifetimeStatistics {
        core::usize mWaitingObjects{};
        core::usize mOpenRecordings{};
    };

    /**
     * Destroys what nobody holds any more, once no recording can use it.
     *
     * Every recording gets a number when it opens. An object whose last handle goes is stamped with the
     * newest number: only a recording opened before can name it. When none of those is left, neither the
     * GPU Device nor a thread that still records can reach it. So a command list needs no references
     * to what it uses.
     *
     * Known as epoch-based reclamation: T. Hart, P. McKenney, A. Demke Brown, "Making Lockless
     * Synchronization Fast: Performance Implications of Memory Reclamation", IPDPS 2006.
     *
     * One per device, for the backends whose API leaves lifetimes to the application.
     */
    class ResourceLifetimes final {
    public:
        /** A command list opened. @returns The recording's number, for EndRecording. */
        MKT_NODISCARD auto BeginRecording( eastl::string_view name ) -> core::u64;

        /** The GPU Device is done with a recording, or it was thrown away. Zero is no recording. */
        auto EndRecording( core::u64 recording ) -> void;

        /** The last handle to an object went. From any thread. One that somebody holds after all is left alone. */
        auto Retire( const DeviceObject *object ) -> void;

        /** Destroys what is out of reach. Once a frame; reports a recording that never ends. */
        auto Collect() -> void;

        /** Destroys everything that waits, when the device is idle for good. */
        auto Clear() -> void;

        MKT_NODISCARD auto GetStatistics() const -> LifetimeStatistics;

    private:
        // [Internal types]
        struct Recording {
            core::u64 mNumber{};
            core::u32 mAge{};// in calls of Collect
            eastl::string mName{};
        };

        /** A list that is recorded and never submitted would keep everything alive. */
        static constexpr core::u32 kForgottenAge{ 600 };

    private:
        // [Internal usage]
        /** @returns Whether anything was destroyed: it may have held the last handle to something else. */
        auto Destroy( core::u64 end ) -> bool;

    private:
        mutable std::mutex mMutex{};

        // Numbers rise, so the first is the oldest.
        eastl::vector<Recording> mRecordings{};
        core::u64 mLatest{};

        // In the order they came, and the newest recording when each did.
        eastl::deque<const DeviceObject *> mObjects{};
        ankerl::unordered_dense::map<const DeviceObject *, core::u64> mRetiredAt{};
    };
}

#endif// MIKOTO_RENDERER_RHI_RESOURCE_LIFETIMES_HH
