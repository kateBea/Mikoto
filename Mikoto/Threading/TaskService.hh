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

#ifndef MIKOTO_THREADING_TASK_SERVICE_HH
#define MIKOTO_THREADING_TASK_SERVICE_HH

#include <mutex>

#include <EASTL/utility.h>
#include <EASTL/vector.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/functional.h>

#include <ankerl/unordered_dense.h>

#include <taskflow/taskflow.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>
#include <Core/Profiler.hh>
#include <Core/Singleton.hh>

#include <Memory/HeapAllocator.hh>

#include <Threading/TaskManager.hh>

namespace mikoto::threading {

    /** Settings of the task service. Without an executor it makes its own. */
    struct TaskServiceCreateInfo {
        tf::Executor* mExecutor{};
    };

    /** The engine's worker threads: single tasks, task graphs, parallel loops, and work that has to run on the main thread. */
    class TaskService final : public core::ServiceBase, public core::Singleton<TaskService> {
    public:
        explicit TaskService( const TaskServiceCreateInfo& options );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        /** Runs a graph. Waiting from inside a task is allowed: the worker helps out meanwhile. */
        auto ExecuteTaskGraph( tf::Taskflow& flow, bool wait ) -> void;

        /** Runs a function on the main thread in the next frame. Dropped after shutdown began. */
        template<typename Func>
        auto PushMainThreadTask( Func&& func ) -> void {
            const std::lock_guard lock{ mMainThreadTasksMutex };

            if ( !mAcceptingMainThreadTasks ) {
                return;
            }

            mMainThreadTasks.emplace_back( eastl::forward<Func>( func ) );
        }

        /** Runs what was pushed until now. Tasks they push wait for the next frame. */
        auto ExecuteMainThreadTasks() -> void;

        /** Runs a function on a worker. Arguments are copied; nobody hears when it is done. What it allocates counts to the caller. */
        template<typename Func, typename... Args>
        auto ExecuteWorkerTask( Func&& func, Args&&... args ) -> void {
            auto newTask{
                eastl::function<void()>{
                    std::bind( eastl::forward<Func>( func ),
                    eastl::forward<Args>( args )... )
                }
            };

            mTaskManager->SubmitTask( [task = eastl::move( newTask ), owner = memory::GetCurrentAllocationCategory()] {
                const memory::AllocationScope allocations{ owner };
                task();
            } );
        }

        /** Runs a function for every entry and waits for all. Keys and values are copied. */
        template<typename KeyType, typename ValueType, typename Func>
        auto ExecuteParallelFor(const ankerl::unordered_dense::map<KeyType, ValueType>& map, Func&& func) -> void {
            tf::Taskflow flow{};
            for (const auto& [key, value]: map) {
                flow.emplace([key, value, f = eastl::forward<Func>(func)]() mutable {
                    f(key, value);
                });
            }

            mTaskManager->Execute( flow ).wait();
        }

        MKT_NODISCARD auto GetWorkersCount() const -> core::u32;

    private:
        // Publication and shutdown share one lock; callback execution never holds it.
        std::mutex mMainThreadTasksMutex{};

        eastl::unique_ptr<TaskManager> mTaskManager{};
        eastl::vector<eastl::function<void()>> mMainThreadTasks{};

        bool mAcceptingMainThreadTasks{};
    };
}// namespace mikoto::threading

#endif// MIKOTO_THREADING_TASK_SERVICE_HH
