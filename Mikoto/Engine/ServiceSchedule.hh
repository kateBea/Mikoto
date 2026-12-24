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

#ifndef MIKOTO_ENGINE_SERVICE_SCHEDULE_HH
#define MIKOTO_ENGINE_SERVICE_SCHEDULE_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>
#include <EASTL/functional.h>
#include <EASTL/unique_ptr.h>

#include <taskflow/taskflow.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::engine {

    /** A service in a schedule and the ones that come before it. */
    struct ServiceScheduleNode {
        core::cstr mName{ "Unnamed service" };
        bool mMainThread{ false };
        eastl::vector<core::usize> mDependencies{};
    };

    // Compiles a dependency DAG into reusable worker taskflows separated by
    // main-thread calls. Build/Clear/Run belong to the engine's owning thread;
    // Run joins every worker batch before returning, including on failure.
    /** Runs a set of services in an order that respects their dependencies, side by side where that allows it. */
    class ServiceSchedule final {
    public:
        static constexpr core::usize kNoNode{ ~core::usize{} };

        ServiceSchedule() = default;

        DISABLE_COPY_AND_MOVE_FOR( ServiceSchedule );

        auto Build( eastl::span<const ServiceScheduleNode> nodes, eastl::function<void( core::usize )> callback, core::cstr name ) -> void;

        /**
         * Runs every batch in order.
         * @param executor Runs the worker batches.
         * @param poll Called on the calling thread while a worker batch runs ( with kNoNode ) and
         * before each main-thread call ( with its node ), so the caller can keep a window
         * responsive ( the editor's splash ).
         */
        auto Run( tf::Executor& executor, const eastl::function<void( core::usize )>& poll = {} ) -> void;

        auto Clear() -> void;

    private:
        // [Internal types]
        struct Batch {
            core::usize mMainThreadNode{};
            eastl::unique_ptr<tf::Taskflow> mWorkers{};
        };

    private:
        eastl::function<void( core::usize )> mCallback{};
        eastl::vector<Batch> mBatches{};
    };
}// namespace mikoto::engine

#endif// MIKOTO_ENGINE_SERVICE_SCHEDULE_HH
