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

#ifndef MIKOTO_APPLICATION_BACKGROUND_TASKS_HH
#define MIKOTO_APPLICATION_BACKGROUND_TASKS_HH

#include <atomic>
#include <chrono>
#include <future>
#include <mutex>

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {
    /**
     * What a running background task reports while it works.
     *
     * Written by the task's worker, read by the status bar on the main thread.
     */
    class BackgroundTaskProgress final {
    public:
        /** The number of items the task will process; 0 shows an indeterminate bar. */
        auto SetTotal( core::usize total ) -> void;

        /** Names the item the worker starts on, such as a file name. */
        auto Begin( eastl::string_view item ) -> void;

        /** Marks one more item as done. */
        auto Advance() -> void;

        /** Asks the worker to stop; it does so at its next IsCancelled() check. */
        auto RequestCancel() -> void;

        /** Whether the user cancelled the task: workers check it between items and stop early. */
        MKT_NODISCARD auto IsCancelled() const -> bool;

        MKT_NODISCARD auto GetTotal() const -> core::usize;
        MKT_NODISCARD auto GetItem() const -> eastl::string;
        MKT_NODISCARD auto GetCompleted() const -> core::usize;

    private:
        std::atomic<core::usize> mCompleted{};
        std::atomic<core::usize> mTotal{};
        std::atomic<bool> mCancelled{};

        mutable std::mutex mItemMutex{};
        eastl::string mItem{};
    };

    /** How a task ended. */
    struct BackgroundTaskResult {
        eastl::string mTitle{};
        eastl::string mError{}; /**< empty when all went well */
        core::f64 mSeconds{};
        bool mIsCancelled{};
    };

    /** A copy of one task's state for the UI. */
    struct BackgroundTaskStatus {
        eastl::string mKey{};
        eastl::string mTitle{};
        eastl::string mItem{};
        core::usize mCompleted{};
        core::usize mTotal{};
        bool mCancelling{};
    };

    /**
     * Editor work that runs on worker threads while the editor stays responsive.
     *
     * Each task runs once on its own worker, reports through a BackgroundTaskProgress,
     * and returns a finisher that Update() runs back on the main thread ( to refresh
     * panels, log results ). Tasks share a key when they must not overlap, such as
     * two jobs writing the same files; Start() refuses a key that is still running.
     * Cancelling is cooperative: the worker stops at its next IsCancelled() check and its
     * finisher still runs, so it can report what it did before stopping.
     *
     * Workers must only touch what they own or what is thread-safe ( files, the
     * asset registry's guarded caches ), never live editor or scene state. Every
     * method is called on the main thread.
     */
    class BackgroundTasks final {
    public:
        /** Main-thread work to do once the worker finished. */
        using Finisher = eastl::function<void()>;

        /** The worker's body; its returned finisher may be empty. */
        using Work = eastl::function<Finisher( BackgroundTaskProgress & )>;

        BackgroundTasks() = default;
        BackgroundTasks( const BackgroundTasks & ) = delete;

        auto operator=( const BackgroundTasks & ) -> BackgroundTasks & = delete;

        /** Runs the finishers of tasks whose workers are done; logs their errors. */
        auto Update() -> void;

        /** Waits for every worker and drops their finishers ( editor shutdown ). */
        auto Wait() -> void;

        /** Is told about every task that ends, after its finisher. */
        auto SetOnFinished( eastl::function<void( const BackgroundTaskResult & )> listener ) -> void;

        /** Asks the task with @p key to stop early; nothing happens when none runs. */
        auto Cancel( eastl::string_view key ) -> void;

        /**
         * Starts @p work on a worker.
         * @param key Tasks with the same key never run together.
         * @param title Shown in the status bar while the task runs.
         * @returns False, and starts nothing, while a task with @p key is still running.
         */
        MKT_NODISCARD auto Start( eastl::string key, eastl::string title, Work work ) -> bool;

        MKT_NODISCARD auto IsBusy() const -> bool;
        MKT_NODISCARD auto IsRunning( eastl::string_view key ) const -> bool;
        MKT_NODISCARD auto GetStatus() const -> eastl::vector<BackgroundTaskStatus>;

        /** Waits for running workers; their finishers are dropped. */
        ~BackgroundTasks();

    private:
        // [Internal types]
        struct Task {
            eastl::string mKey{};
            eastl::string mTitle{};
            eastl::unique_ptr<BackgroundTaskProgress> mProgress{};
            std::future<Finisher> mWorker{};
            std::chrono::steady_clock::time_point mStart{};
        };

    private:
        eastl::vector<Task> mTasks{};
        eastl::function<void( const BackgroundTaskResult & )> mOnFinished{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_BACKGROUND_TASKS_HH
