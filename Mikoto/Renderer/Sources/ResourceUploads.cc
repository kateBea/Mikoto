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

#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/ResourceUploads.hh>

namespace mikoto::renderer::rhi {
    using namespace mikoto::core;

    // On their way at once. Beyond this an upload waits for the oldest: every one holds a copy of its bytes.
    static constexpr usize kMaximumPendingBytes{ usize{ 128 } << 20 };
    static constexpr usize kMaximumPendingUploads{ 64 };
    // Kept for the next uploads, per queue. A level that loads needs more for a moment.
    static constexpr usize kMaximumIdleLists{ 8 };
    static constexpr u64 kWaitMilliseconds{ 1000 };

    ResourceUploads::ResourceUploads( IGpuDevice &device )
        : mDevice{ MKT_ADDRESSOF( device ) } {
    }

    auto ResourceUploads::Submit( const QueueType type, const eastl::string_view name, const usize bytes, const eastl::function<void( ICommandList & )> &record ) -> void {
        MKT_BEGIN_PROFILER();

        // Without a queue of its own, a type shares another's: uploads count for the queue they run on.
        auto *queue{ mDevice->GetQueue( type ) };
        const auto runsOn{ queue->GetType() };

        // Before the copy is made.
        {
            const std::lock_guard submitLock{ mSubmitMutex };
            MakeRoom( bytes );
        }

        auto commands{ TakeList( runsOn ) };
        commands->Open( { .mScopeName = eastl::string{ name } } );
        record( *commands );
        commands->Close();

        const std::lock_guard submitLock{ mSubmitMutex };

        auto &timeline{ mTimelines[as<usize>( runsOn )] };

        // Only submissions touch the fence, one at a time.
        if ( !timeline.mFence ) {
            const auto fence{ mDevice->CreateFence( 0 ) };
            const std::lock_guard lock{ mStateMutex };
            timeline.mFence = fence;
        }

        const auto value{ timeline.mSubmitted + 1 };
        queue->ExecuteCommandLists( SubmitInfo{}
            .AddCommandList( commands )
            .AddSignal( timeline.mFence, value ) );

        const std::lock_guard lock{ mStateMutex };
        timeline.mSubmitted = value;
        mPendingBytes += bytes;
        mUploads.push_back( Upload{
            .mType = runsOn,
            .mValue = value,
            .mBytes = bytes,
            .mCommands = commands,
        } );
    }

    auto ResourceUploads::TakeList( const QueueType type ) -> CommandListHandle {
        {
            const std::lock_guard lock{ mStateMutex };
            auto &idle{ mTimelines[as<usize>( type )].mIdleLists };

            if ( !idle.empty() ) {
                const auto list{ idle.back() };
                idle.pop_back();
                return list;
            }
        }

        return mDevice->CreateCommandList( type );
    }

    // With mSubmitMutex held: nothing new is submitted meanwhile.
    auto ResourceUploads::MakeRoom( const usize bytes ) -> void {
        while ( true ) {
            TakeFinished();

            FenceHandle fence{};
            u64 value{};

            {
                const std::lock_guard lock{ mStateMutex };

                if ( mUploads.empty() || ( mPendingBytes + bytes <= kMaximumPendingBytes && mUploads.size() < kMaximumPendingUploads ) ) {
                    return;
                }

                const auto &oldest{ mUploads.front() };
                fence = mTimelines[as<usize>( oldest.mType )].mFence;
                value = oldest.mValue;
            }

            while ( !fence->Wait( value, kWaitMilliseconds ) ) {
            }
        }
    }

    auto ResourceUploads::TakeFinished() -> void {
        // Let go of outside the lock: the last handle to a list or a texture may destroy it here.
        eastl::vector<Upload> finished{};

        {
            const std::lock_guard lock{ mStateMutex };

            const auto isFinished{ [this]( const Upload &upload ) {
                return mTimelines[as<usize>( upload.mType )].mFence->GetCompletionValue() >= upload.mValue;
            } };

            for ( auto &upload: mUploads ) {
                if ( isFinished( upload ) ) {
                    mPendingBytes -= upload.mBytes;
                    finished.push_back( eastl::move( upload ) );
                }
            }

            mUploads.erase( eastl::remove_if( mUploads.begin(), mUploads.end(), []( const Upload &upload ) {
                return !upload.mCommands;
            } ), mUploads.end() );
        }

        // The memory they copied from is free for the next uploads at once.
        for ( auto &upload: finished ) {
            upload.mCommands->ReleaseCompletedResources();
        }

        const std::lock_guard lock{ mStateMutex };

        for ( auto &upload: finished ) {
            if ( auto &idle{ mTimelines[as<usize>( upload.mType )].mIdleLists }; idle.size() < kMaximumIdleLists ) {
                idle.push_back( eastl::move( upload.mCommands ) );
            }
        }
    }

    auto ResourceUploads::Collect() -> void {
        MKT_BEGIN_PROFILER();
        TakeFinished();

        eastl::vector<CommandListHandle> idle{};

        {
            const std::lock_guard lock{ mStateMutex };

            for ( const auto &timeline: mTimelines ) {
                idle.insert( idle.end(), timeline.mIdleLists.begin(), timeline.mIdleLists.end() );
            }
        }

        // The queue may have known a moment later than the upload's fence.
        for ( auto &list: idle ) {
            list->ReleaseCompletedResources();
        }
    }

    auto ResourceUploads::Clear() -> void {
        eastl::vector<Upload> uploads{};
        eastl::array<Timeline, kQueueTypeCount> timelines{};

        const std::lock_guard submitLock{ mSubmitMutex };
        const std::lock_guard lock{ mStateMutex };
        uploads.swap( mUploads );
        eastl::swap( timelines, mTimelines );
        mPendingBytes = 0;
    }

    auto ResourceUploads::TakeWaits( const QueueType type, const SubmitInfo &submitInfo ) -> eastl::fixed_vector<SignalInfo, 5> {
        eastl::fixed_vector<SignalInfo, 5> waits{};
        const std::lock_guard lock{ mStateMutex };

        // An upload fills what nobody knows yet, so it needs nothing of the others.
        const bool isUpload{ eastl::any_of( submitInfo.mSignals.begin(), submitInfo.mSignals.end(), [this]( const SignalInfo &signal ) {
            return eastl::any_of( mTimelines.begin(), mTimelines.end(), [&signal]( const Timeline &timeline ) {
                return timeline.mFence && timeline.mFence.GetPtr() == signal.mSignalFence.GetPtr();
            } );
        } ) };

        if ( isUpload ) {
            return waits;
        }

        // The queue's own uploads too: what they write in buffers ends without a barrier.
        for ( auto &timeline: mTimelines ) {
            auto &waited{ timeline.mWaited[as<usize>( type )] };

            if ( timeline.mSubmitted > waited ) {
                waited = timeline.mSubmitted;
                waits.push_back( SignalInfo{ .mSignalValue = waited, .mSignalFence = timeline.mFence } );
            }
        }

        return waits;
    }
}
