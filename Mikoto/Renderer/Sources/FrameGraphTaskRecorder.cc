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

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Logging/Assert.hh>

#include <Renderer/Core/FrameGraphScheduler.hh>
#include <Renderer/Core/FrameGraphTaskRecorder.hh>

namespace mikoto::renderer {

    FGTaskRecorder::FGTaskRecorder( rhi::IGpuDevice *device )
        : mDevice{ device } {
        if ( !mDevice ) {
            MKT_THROW_INVALID_ARGUMENT( "Frame graph task recorder requires a GPU device." );
        }
    }

    auto FGTaskRecorder::Assign( FGSchedule &schedule ) -> void {
        for ( auto &queue: mQueues ) {
            queue.mAcquired = 0;
        }

        for ( auto &batch: schedule.mBatches ) {
            auto &queue{ GetQueue( batch.mQueue ) };

            batch.mCommands = GetCommands( batch.mQueue, queue.mAcquired );
            batch.mSignal = 0;

            ++queue.mAcquired;
        }

        // Only batches somebody waits for signal. Values rise in batch order, which is
        // each queue's submission order.
        eastl::vector<bool> waited( schedule.mBatches.size(), false );

        for ( const auto &batch: schedule.mBatches ) {
            for ( const auto wait: batch.mWaits ) {
                waited[wait] = true;
            }
        }

        for ( core::u32 index{}; index < schedule.mBatches.size(); ++index ) {
            if ( !waited[index] ) {
                continue;
            }

            auto &batch{ schedule.mBatches[index] };
            ( void )GetTimeline( batch.mQueue );

            batch.mSignal = ++GetQueue( batch.mQueue ).mValue;
        }
    }

    auto FGTaskRecorder::Submit( const FGSchedule &schedule, FGScheduler &scheduler, rhi::FenceHandle frameFence, core::u64 frameValue ) -> void {
        // Graphics batches first, in frame order; the scheduler orders the other queues'
        // batches between them through their timeline waits.
        for ( core::u32 index{}; index < schedule.mBatches.size(); ++index ) {
            const auto &batch{ schedule.mBatches[index] };

            auto info{ rhi::SubmitInfo{}
                .AddCommandList( batch.mCommands ) };

            for ( const auto wait: batch.mWaits ) {
                const auto &producer{ schedule.mBatches[wait] };
                info.AddWait( GetTimeline( producer.mQueue ), producer.mSignal );
            }

            if ( batch.mSignal != 0 ) {
                info.AddSignal( GetTimeline( batch.mQueue ), batch.mSignal );
            }

            // Every other batch returns before the last graphics batch, so this covers the frame.
            if ( index + 1 == schedule.mGraphicsBatchCount ) {
                info.AddSignal( frameFence, frameValue );
            }

            scheduler.Push( batch.mQueue, info );
        }
    }

    auto FGTaskRecorder::GetQueueName( rhi::QueueType queue ) -> core::cstr {
        switch ( queue ) {
            case rhi::QueueType::eGraphics:
                return "Graphics";
            case rhi::QueueType::eCompute:
                return "Compute";
            case rhi::QueueType::eTransfer:
                return "Transfer";
            case rhi::QueueType::eVideoDecode:
                return "VideoDecode";
            case rhi::QueueType::eVideoEncode:
                return "VideoEncode";
            case rhi::QueueType::ePresent:
                return "Present";
            default:
                return "Unknown";
        }
    }

    auto FGTaskRecorder::GetQueue( rhi::QueueType queue ) -> QueueRecording & {
        MKT_ASSERT( queue != rhi::QueueType::eInvalid, "A frame graph recording requires a queue." );
        return mQueues[static_cast<core::usize>( queue )];
    }

    auto FGTaskRecorder::GetCommands( rhi::QueueType queue, core::u32 ordinal ) -> rhi::CommandListHandle {
        auto &commands{ GetQueue( queue ).mCommands };

        while ( commands.size() <= ordinal ) {
            auto list{ mDevice->CreateCommandList( queue ) };

            if ( commands.empty() ) {
                list->SetDebugName( string::Format( "FG {}Commands", GetQueueName( queue ) ) );
            }
            else {
                list->SetDebugName( string::Format( "FG {}Commands {}", GetQueueName( queue ), commands.size() ) );
            }

            commands.push_back( eastl::move( list ) );
        }

        return commands[ordinal];
    }

    auto FGTaskRecorder::GetTimeline( rhi::QueueType queue ) -> rhi::FenceHandle {
        auto &recording{ GetQueue( queue ) };

        if ( !recording.mTimeline ) {
            recording.mTimeline = mDevice->CreateFence( 0 );
        }

        return recording.mTimeline;
    }
}// namespace mikoto::renderer
