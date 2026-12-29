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

#ifndef MIKOTO_CORE_WORK_STATUS_HH
#define MIKOTO_CORE_WORK_STATUS_HH

#include <chrono>
#include <future>

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::core {

    /**
     * What is being worked on right now, in words, for a window that waits for it, such as the
     * editor's splash. Work on any thread says so with a WorkScope. Most of the time nobody
     * listens, and that costs next to nothing.
     */
    class WorkStatus final {
    public:
        using Listener = eastl::function<void()>;

        /** How often a thread that listens looks up while it waits: one frame at 60 Hz. */
        static constexpr std::chrono::milliseconds kInterval{ 16 };

        /** Calls @p listener on this thread whenever something may have changed, until it is replaced by an empty one. */
        static auto SetListener( Listener listener ) -> void;

        /** Whether this is the thread that listens. */
        MKT_NODISCARD static auto IsListening() -> bool;

        /** Calls the listener. Only for the thread that listens, while it waits for others. */
        static auto Update() -> void;

        /** The newest work that isn't done; empty without any. */
        MKT_NODISCARD static auto GetText() -> eastl::string;

        /** Waits for a future, and keeps the listener up to date meanwhile if this is its thread. */
        template<typename FutureType>
        static auto Wait( const FutureType &future ) -> void {
            while ( IsListening() && future.wait_for( kInterval ) != std::future_status::ready ) {
                Update();
            }

            future.wait();
        }
    };

    /** Work that lasts as long as this: "Compiling Sky_Frag". */
    class WorkScope final : public INonCopyable, public INonMoveable {
    public:
        WorkScope( eastl::string_view verb, eastl::string_view subject );
        ~WorkScope();

    private:
        u64 mID{}; /**< Zero when nobody listened at its start. */
    };
}// namespace mikoto::core

#endif// MIKOTO_CORE_WORK_STATUS_HH
