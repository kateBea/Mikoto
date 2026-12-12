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
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <ankerl/unordered_dense.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Renderer/Core/FrameGraphScheduler.hh>
#include <Renderer/Core/RenderSystem.hh>

namespace mikoto::renderer {

    // Keeps one entry per fence: the highest value waited for or signaled.
    static auto AddFenceValue( auto &entries, const rhi::SignalInfo &info ) -> void {
        for ( auto &entry: entries ) {
            if ( entry.mSignalFence == info.mSignalFence ) {
                entry.mSignalValue = eastl::max( entry.mSignalValue, info.mSignalValue );
                return;
            }
        }

        entries.push_back( info );
    }

    FGScheduler::FGScheduler( rhi::IGpuDevice *device )
        : mDevice{ device } {
        if ( !mDevice ) {
            MKT_THROW_INVALID_ARGUMENT( "Frame graph scheduler requires a GPU device." );
        }
    }

    auto FGScheduler::Push( rhi::QueueType queue, const rhi::SubmitInfo &info ) -> void {
        MKT_BEGIN_PROFILER();

        if ( info.mCommands.empty() && info.mWaits.empty() && info.mSignals.empty() ) {
            return;
        }

        Submission submission{
            .mQueueType = queue,
            .mQueue = mDevice->GetQueue( queue ),
        };

        submission.mInfo.mCommands = info.mCommands;

        for ( const auto &wait: info.mWaits ) {
            AddFenceValue( submission.mInfo.mWaits, wait );
        }

        for ( const auto &signal: info.mSignals ) {
            AddFenceValue( submission.mInfo.mSignals, signal );
        }

        Validate( submission );

        const std::lock_guard lock{ mMutex };

        for ( const auto &pending: mSubmissions ) {
            for ( const auto &queued: pending.mInfo.mCommands ) {
                for ( const auto &command: submission.mInfo.mCommands ) {
                    if ( queued.GetPtr() == command.GetPtr() ) {
                        MKT_THROW_INVALID_ARGUMENT( "A command list cannot be queued for execution more than once." );
                    }
                }
            }
        }

        mSubmissions.push_back( eastl::move( submission ) );
    }

    auto FGScheduler::Validate( const Submission &submission ) const -> void {
        if ( !submission.mQueue ) {
            MKT_THROW_INVALID_ARGUMENT( "Frame graph submission targets an unavailable queue." );
        }

        const auto &commands{ submission.mInfo.mCommands };

        for ( core::usize index{}; index < commands.size(); ++index ) {
            const auto &command{ commands[index] };

            if ( !command || command->GetOwningDevice() != mDevice || mDevice->GetQueue( command->GetQueueType() ) != submission.mQueue ) {
                MKT_THROW_INVALID_ARGUMENT( "Frame graph command list must belong to the target device and queue." );
            }

            for ( core::usize previous{}; previous < index; ++previous ) {
                if ( commands[previous].GetPtr() == command.GetPtr() ) {
                    MKT_THROW_INVALID_ARGUMENT( "Frame graph submission contains the same command list twice." );
                }
            }
        }

        const auto checkFence{ [this]( const rhi::SignalInfo &info, core::cstr message ) {
            if ( !info.mSignalFence || info.mSignalFence->GetOwningDevice() != mDevice ) {
                MKT_THROW_INVALID_ARGUMENT( message );
            }
        } };

        for ( const auto &wait: submission.mInfo.mWaits ) {
            checkFence( wait, "Frame graph wait requires a fence from the target device." );
        }

        for ( const auto &signal: submission.mInfo.mSignals ) {
            checkFence( signal, "Frame graph signal requires a fence from the target device." );

            for ( const auto &wait: submission.mInfo.mWaits ) {
                if ( signal.mSignalFence == wait.mSignalFence && signal.mSignalValue <= wait.mSignalValue ) {
                    MKT_THROW_INVALID_ARGUMENT( "A submission must signal a value greater than its wait on the same fence." );
                }
            }
        }
    }

    auto FGScheduler::GetExecutionOrder() -> eastl::vector<core::usize> {
        MKT_BEGIN_PROFILER();

        struct Signal {
            core::usize mSubmission{};
            core::u64 mValue{};
        };

        struct Fence {
            rhi::FenceHandle mHandle{};
            core::u64 mCompleted{};
            eastl::vector<Signal> mSignals{};
        };

        ankerl::unordered_dense::map<const rhi::IFence *, Fence> fences{};

        const auto getFence{ [&fences]( const rhi::FenceHandle &fence ) -> Fence & {
            auto [entry, inserted]{ fences.try_emplace( fence.GetPtr() ) };

            if ( inserted ) {
                entry->second.mHandle = fence;
                entry->second.mCompleted = fence->GetCompletionValue();
            }

            return entry->second;
        } };

        const auto count{ mSubmissions.size() };
        eastl::vector<eastl::vector<core::usize>> successors( count );
        eastl::vector<core::usize> inDegree( count, 0 );

        const auto depend{ [&]( core::usize producer, core::usize consumer ) {
            if ( producer != consumer &&
                 eastl::find( successors[producer].begin(), successors[producer].end(), consumer ) == successors[producer].end() ) {
                successors[producer].push_back( consumer );
                ++inDegree[consumer];
            }
        } };

        for ( core::usize index{}; index < count; ++index ) {
            for ( const auto &signal: mSubmissions[index].mInfo.mSignals ) {
                auto &fence{ getFence( signal.mSignalFence ) };

                if ( signal.mSignalValue <= fence.mCompleted ) {
                    MKT_THROW_INVALID_ARGUMENT( "Frame graph fence signals must increase beyond their completed value." );
                }

                fence.mSignals.push_back( Signal{ index, signal.mSignalValue } );
            }
        }

        // Signals of one fence happen in value order.
        for ( auto &[handle, fence]: fences ) {
            eastl::sort( fence.mSignals.begin(), fence.mSignals.end(), []( const Signal &left, const Signal &right ) {
                return left.mValue < right.mValue;
            } );

            for ( core::usize index{ 1 }; index < fence.mSignals.size(); ++index ) {
                if ( fence.mSignals[index - 1].mValue == fence.mSignals[index].mValue ) {
                    MKT_THROW_INVALID_ARGUMENT( "Two frame graph submissions cannot signal the same fence value." );
                }

                depend( fence.mSignals[index - 1].mSubmission, fence.mSignals[index].mSubmission );
            }
        }

        // A wait follows the first submission signaling at least its value. Waits with no
        // pushed producer stay external.
        for ( core::usize index{}; index < count; ++index ) {
            for ( const auto &wait: mSubmissions[index].mInfo.mWaits ) {
                const auto &fence{ getFence( wait.mSignalFence ) };

                if ( wait.mSignalValue <= fence.mCompleted ) {
                    continue;
                }

                for ( const auto &signal: fence.mSignals ) {
                    if ( signal.mValue >= wait.mSignalValue ) {
                        depend( signal.mSubmission, index );
                        break;
                    }
                }
            }
        }

        // A queue runs its submissions in submission order. Without this edge a batch that waits
        // for another queue lets the next batch of its own queue, waiting for nothing, be
        // submitted first, and that batch then runs before the work it was recorded after.
        for ( core::usize index{}; index < count; ++index ) {
            for ( auto previous{ index }; previous-- > 0; ) {
                if ( mSubmissions[previous].mQueueType == mSubmissions[index].mQueueType ) {
                    depend( previous, index );
                    break;
                }
            }
        }

        // Kahn's sort, always taking the earliest pushed ready submission so the push
        // order holds wherever no dependency requires another.
        eastl::vector<core::usize> order{};
        eastl::vector<bool> scheduled( count, false );
        order.reserve( count );

        while ( order.size() < count ) {
            core::usize next{ count };

            for ( core::usize index{}; index < count; ++index ) {
                if ( !scheduled[index] && inDegree[index] == 0 ) {
                    next = index;
                    break;
                }
            }

            if ( next == count ) {
                MKT_THROW_RUNTIME_ERROR( "Frame graph submissions contain a fence dependency cycle." );
            }

            scheduled[next] = true;
            order.push_back( next );

            for ( const auto successor: successors[next] ) {
                --inDegree[successor];
            }
        }

        // Host submission order alone cannot order signals on different GPU queues.
        // Chain increasing values of the same fence with an actual GPU wait.
        for ( const auto &[handle, fence]: fences ) {
            for ( core::usize index{ 1 }; index < fence.mSignals.size(); ++index ) {
                const auto &previous{ fence.mSignals[index - 1] };
                const auto &signal{ fence.mSignals[index] };

                if ( mSubmissions[previous.mSubmission].mQueue != mSubmissions[signal.mSubmission].mQueue ) {
                    AddFenceValue( mSubmissions[signal.mSubmission].mInfo.mWaits, rhi::SignalInfo{ previous.mValue, fence.mHandle } );
                }
            }
        }

        return order;
    }

    auto FGScheduler::Execute() -> void {
        MKT_BEGIN_PROFILER();

        const std::lock_guard lock{ mMutex };

        if ( mSubmissions.empty() ) {
            return;
        }

        const auto order{ GetExecutionOrder() };
        core::usize enqueued{};

        try {
            for ( const auto index: order ) {
                // Native execution stays on the render-context thread, including OpenGL.
                // Separate batches preserve waits and signals even when queue roles alias.
                auto info{ mSubmissions[index].mInfo };
                RenderSystem::Get()->BatchSubmission( eastl::move( info ), mSubmissions[index].mQueueType );
                ++enqueued;
            }
        } catch ( ... ) {
            // Accepted batches already belong to the render context; never enqueue them twice.
            for ( core::usize index{}; index < enqueued; ++index ) {
                mSubmissions[order[index]].mQueue = nullptr;
            }

            eastl::erase_if( mSubmissions, []( const Submission &submission ) {
                return !submission.mQueue;
            } );

            throw;
        }

        mSubmissions.clear();
    }
}// namespace mikoto::renderer
