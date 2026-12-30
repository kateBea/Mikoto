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

#include <chrono>
#include <exception>

#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <Application/BackgroundTasks.hh>

#include <Logging/Logger.hh>

namespace mikoto::editor {
    auto BackgroundTaskProgress::SetTotal( core::usize total ) -> void {
        mTotal.store( total, std::memory_order_relaxed );
    }

    auto BackgroundTaskProgress::Begin( eastl::string_view item ) -> void {
        const std::lock_guard lock{ mItemMutex };
        mItem = item;
    }

    auto BackgroundTaskProgress::Advance() -> void {
        mCompleted.fetch_add( 1, std::memory_order_relaxed );
    }

    auto BackgroundTaskProgress::RequestCancel() -> void {
        mCancelled.store( true, std::memory_order_relaxed );
    }

    auto BackgroundTaskProgress::IsCancelled() const -> bool {
        return mCancelled.load( std::memory_order_relaxed );
    }

    auto BackgroundTaskProgress::GetCompleted() const -> core::usize {
        return mCompleted.load( std::memory_order_relaxed );
    }

    auto BackgroundTaskProgress::GetTotal() const -> core::usize {
        return mTotal.load( std::memory_order_relaxed );
    }

    auto BackgroundTaskProgress::GetItem() const -> eastl::string {
        const std::lock_guard lock{ mItemMutex };
        return mItem;
    }

    BackgroundTasks::~BackgroundTasks() {
        Wait();
    }

    auto BackgroundTasks::Start( eastl::string key, eastl::string title, Work work ) -> bool {
        if ( IsRunning( key ) ) {
            return false;
        }

        auto progress{ eastl::make_unique<BackgroundTaskProgress>() };
        auto *report{ progress.get() };

        // The progress object outlives the worker: Update() and Wait() only drop a task once its future is ready.
        auto worker{ std::async( std::launch::async, [work = eastl::move( work ), report]() {
            return work( *report );
        } ) };

        mTasks.push_back( Task{ .mKey = eastl::move( key ), .mTitle = eastl::move( title ), .mProgress = eastl::move( progress ), .mWorker = eastl::move( worker ),
            .mStart = std::chrono::steady_clock::now() } );
        return true;
    }

    auto BackgroundTasks::SetOnFinished( eastl::function<void( const BackgroundTaskResult & )> listener ) -> void {
        mOnFinished = eastl::move( listener );
    }

    auto BackgroundTasks::Update() -> void {
        // Finishers may start new tasks, so collect the finished ones before running any.
        eastl::vector<eastl::pair<BackgroundTaskResult, Finisher>> finished{};

        for ( auto it{ mTasks.begin() }; it != mTasks.end(); ) {
            if ( it->mWorker.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready ) {
                ++it;
                continue;
            }

            BackgroundTaskResult result{
                .mTitle = it->mTitle,
                .mSeconds = std::chrono::duration<core::f64>( std::chrono::steady_clock::now() - it->mStart ).count(),
                .mIsCancelled = it->mProgress->IsCancelled(),
            };
            Finisher finisher{};

            try {
                finisher = it->mWorker.get();
            } catch ( const std::exception &error ) {
                result.mError = error.what();
                MKT_CORE_LOGGER_ERROR( "{} failed: {}", it->mTitle.c_str(), error.what() );
            } catch ( ... ) {
                result.mError = "Unknown error.";
                MKT_CORE_LOGGER_ERROR( "{} failed with an unknown error.", it->mTitle.c_str() );
            }

            finished.emplace_back( eastl::move( result ), eastl::move( finisher ) );
            it = mTasks.erase( it );
        }

        for ( auto &[result, finisher]: finished ) {
            if ( finisher ) {
                try {
                    finisher();
                } catch ( const std::exception &error ) {
                    result.mError = error.what();
                    MKT_CORE_LOGGER_ERROR( "{} could not finish: {}", result.mTitle.c_str(), error.what() );
                }
            }

            if ( mOnFinished ) {
                mOnFinished( result );
            }
        }
    }

    auto BackgroundTasks::Wait() -> void {
        for ( auto &task: mTasks ) {
            if ( task.mWorker.valid() ) {
                task.mWorker.wait();
            }
        }

        mTasks.clear();
    }

    auto BackgroundTasks::Cancel( eastl::string_view key ) -> void {
        for ( auto &task: mTasks ) {
            if ( task.mKey == key ) {
                task.mProgress->RequestCancel();
            }
        }
    }

    auto BackgroundTasks::IsRunning( eastl::string_view key ) const -> bool {
        return eastl::any_of( mTasks.begin(), mTasks.end(), [key]( const Task &task ) {
            return task.mKey == key;
        } );
    }

    auto BackgroundTasks::IsBusy() const -> bool {
        return !mTasks.empty();
    }

    auto BackgroundTasks::GetStatus() const -> eastl::vector<BackgroundTaskStatus> {
        eastl::vector<BackgroundTaskStatus> status{};
        status.reserve( mTasks.size() );

        for ( const auto &task: mTasks ) {
            status.push_back( { .mKey = task.mKey, .mTitle = task.mTitle, .mItem = task.mProgress->GetItem(),
                .mCompleted = task.mProgress->GetCompleted(), .mTotal = task.mProgress->GetTotal(),
                .mCancelling = task.mProgress->IsCancelled() } );
        }

        return status;
    }
}// namespace mikoto::editor
