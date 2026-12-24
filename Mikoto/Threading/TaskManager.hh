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

#ifndef MIKOTO_THREADING_TASK_MANAGER_HH
#define MIKOTO_THREADING_TASK_MANAGER_HH

#include <functional>

#include <taskflow/taskflow.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>

namespace mikoto::threading {

    /** Runs functions on a pool of worker threads. */
    class TaskManager final : public core::ServiceBase {
    public:
        explicit TaskManager( tf::Executor* executor );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        /** Runs a graph. Waiting from inside a task is allowed: the worker helps out meanwhile. */
        auto Submit( tf::Taskflow& flow, bool wait ) -> void;
        auto Execute( tf::Taskflow& flow ) -> tf::Future<void>;

        /** Runs a function on a worker. Nobody hears when it is done. */
        auto SubmitTask( std::function<void()>&& task ) -> void;

        MKT_NODISCARD auto GetWorkersCount() const -> core::u32;

    private:
        tf::Executor* mExecutor{};
    };
}// namespace mikoto::threading

#endif// MIKOTO_THREADING_TASK_MANAGER_HH
