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

#include <Core/Exception.hh>

#include <Renderer/Core/GpuQueryProfiler.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    GpuQueryProfiler::GpuQueryProfiler( renderer::rhi::IGpuDevice* device )
        : mDevice{ device } {
    }

    auto GpuQueryProfiler::SetEnabled( bool enabled ) -> void {
        mEnabled = enabled;
    }

    auto GpuQueryProfiler::SetFrameTimingEnabled( bool enabled ) -> void {
        mFrameTimingEnabled = enabled;
    }

    auto GpuQueryProfiler::SetPassSampling( const core::u32 interval ) -> void {
        mPassSamplingInterval = interval;
    }

    auto GpuQueryProfiler::CapturesPasses() const -> bool {
        return mEnabled || mPassSamplingInterval != 0;
    }

    auto GpuQueryProfiler::IsEnabled() const -> bool {
        return mEnabled;
    }

    auto GpuQueryProfiler::GetSnapshot() const -> const GpuQuerySnapshot& {
        return mSnapshot;
    }

    auto GpuQueryProfiler::GetDroppedSamples() const -> core::u64 {
        return mDropped;
    }

    auto GpuQueryProfiler::GetError() const -> eastl::string_view {
        return mError;
    }

    auto GpuQueryProfiler::InitializeSlot( Slot& slot ) -> void {
        const core::u32 timestampCount{ CapturesPasses() ? 2 + kMaxPasses * 2 : 2 };
        if ( ( !slot.mTimestamps || slot.mTimestamps->GetDescription().mCount < timestampCount ) && mDevice->GetQueryCapabilities( renderer::rhi::QueryType::eTimestamp, renderer::rhi::QueueType::eGraphics ).mSupported ) {
            slot.mTimestamps = mDevice->CreateQueryPool( { .mType = renderer::rhi::QueryType::eTimestamp, .mCount = timestampCount } );
        }

        if ( mEnabled && !slot.mStatistics ) {
            const renderer::rhi::QueryType type{ mDevice->GetQueryCapabilities( renderer::rhi::QueryType::eMeshShader, renderer::rhi::QueueType::eGraphics ).mSupported ? renderer::rhi::QueryType::eMeshShader : renderer::rhi::QueryType::ePipelineStatistics };

            if ( mDevice->GetQueryCapabilities( type, renderer::rhi::QueueType::eGraphics ).mSupported ) {
                slot.mStatistics = mDevice->CreateQueryPool( { .mType = type, .mCount = kMaxStatisticsRanges } );
            }
        }
    }

    auto GpuQueryProfiler::Collect() -> void {
        for ( auto& slot: mSlots ) {
            if ( !slot.mPending || slot.mFence->GetCompletionValue() < slot.mCompletion ) {
                continue;
            }

            GpuQuerySnapshot snapshot{};
            snapshot.mSubmission = slot.mCompletion;

            if ( slot.mTimestamps ) {
                renderer::rhi::QueryResult begin{}, end{};

                if ( !slot.mTimestamps->TryGetResult( 0, *slot.mFence, slot.mCompletion, begin ) ||
                     !slot.mTimestamps->TryGetResult( 1, *slot.mFence, slot.mCompletion, end ) ) {
                    continue;
                }

                snapshot.mHasTiming = true;
                snapshot.mFrameMilliseconds = slot.mTimestamps->GetElapsedMilliseconds( begin.mValues[0], end.mValues[0] );
                bool allPassesReady{ true };

                for ( core::u32 index{}; index < slot.mPassNames.size(); ++index ) {
                    if ( slot.mTimestamps->TryGetResult( 2 + index * 2, *slot.mFence, slot.mCompletion, begin ) &&
                         slot.mTimestamps->TryGetResult( 3 + index * 2, *slot.mFence, slot.mCompletion, end ) ) {
                        // A pass whose end reads earlier than its begin ( a copy-only pass on some
                        // drivers ) has no valid range: unsigned subtraction would wrap to ~1.8e13 ms.
                        if ( end.mValues[0] >= begin.mValues[0] ) {
                            snapshot.mPasses.push_back( { slot.mPassNames[index],
                                slot.mTimestamps->GetElapsedMilliseconds( begin.mValues[0], end.mValues[0] ) } );
                        }
                    }
                    else {
                        allPassesReady = false;
                        break;
                    }
                }

                if ( !allPassesReady ) {
                    continue;
                }
            }

            if ( slot.mStatisticsActive && !ReadStatistics( slot, snapshot.mStatistics ) ) {
                continue;
            }

            // A frame between pass samples keeps the last sampled list.
            if ( !slot.mCaptureDetails && mPassSamplingInterval != 0 ) {
                snapshot.mPasses = mSnapshot.mPasses;
            }

            if ( snapshot.mSubmission > mSnapshot.mSubmission ) {
                mSnapshot = eastl::move( snapshot );
            }

            slot.mPending = false;
        }
    }

    auto GpuQueryProfiler::ReadStatistics( Slot& slot, renderer::rhi::QueryResult& result ) const -> bool {
        result = {};

        for ( core::u32 range{}; range < slot.mStatisticsRanges; ++range ) {
            renderer::rhi::QueryResult part{};

            if ( !slot.mStatistics->TryGetResult( range, *slot.mFence, slot.mCompletion, part ) ) {
                return false;
            }

            // Every range comes from the same pool, so all report the same counters.
            result.mValidMask = part.mValidMask;

            for ( core::usize counter{}; counter < result.mValues.size(); ++counter ) {
                result.mValues[counter] += part.mValues[counter];
            }
        }

        return true;
    }

    auto GpuQueryProfiler::BeginFrame( renderer::rhi::ICommandList& commands, renderer::rhi::FenceHandle completion ) -> void {
        mRecording = nullptr;

        try {
            Collect();

            const bool samplesPasses{ mPassSamplingInterval != 0 && mFrameCount++ % mPassSamplingInterval == 0 };

            if ( !mEnabled && !mFrameTimingEnabled && !samplesPasses ) {
                return;
            }

            if ( !completion ) {
                MKT_THROW_INVALID_ARGUMENT( "GPU profiling requires a submission completion fence." );
            }

            for ( auto& slot: mSlots ) {
                if ( slot.mPending ) {
                    continue;
                }

                InitializeSlot( slot );

                if ( !slot.mTimestamps && ( !mEnabled || !slot.mStatistics ) ) {
                    mError = "This backend exposes no usable timing or pipeline statistics queries.";
                    mEnabled = false;
                    mFrameTimingEnabled = false;
                    return;
                }

                slot.mFence = completion;
                slot.mPassNames.clear();
                slot.mPassActive = false;
                slot.mCaptureDetails = mEnabled || samplesPasses;
                slot.mStatisticsActive = mEnabled && slot.mStatistics;
                slot.mStatisticsOpen = false;
                slot.mStatisticsRanges = 0;

                // Pools are reused only after their submission fence has completed.
                // The ordinary runtime path writes just the two frame endpoints.
                if ( slot.mTimestamps ) {
                    commands.Reset( slot.mTimestamps.GetPtr() );
                    commands.WriteTimestamp( slot.mTimestamps.GetPtr(), 0 );
                }

                // Resets every range here, ahead of all the frame's command lists in submission order.
                if ( slot.mStatisticsActive ) {
                    commands.Reset( slot.mStatistics.GetPtr() );
                }

                mError.clear();
                mRecording = &slot;
                return;
            }

            ++mDropped;
        } catch ( const std::exception& error ) {
            mError = error.what();
            mEnabled = false;
            mFrameTimingEnabled = false;
        }
    }

    auto GpuQueryProfiler::BeginStatistics( renderer::rhi::ICommandList& commands ) -> void {
        if ( !mRecording || !mRecording->mStatisticsActive || mRecording->mStatisticsOpen ) {
            return;
        }

        // A frame split into more lists than the pool holds reports no statistics.
        if ( mRecording->mStatisticsRanges == kMaxStatisticsRanges ) {
            mRecording->mStatisticsActive = false;
            return;
        }

        commands.BeginQuery( mRecording->mStatistics.GetPtr(), mRecording->mStatisticsRanges );
        mRecording->mStatisticsOpen = true;
    }

    auto GpuQueryProfiler::EndStatistics( renderer::rhi::ICommandList& commands ) -> void {
        if ( !mRecording || !mRecording->mStatisticsOpen ) {
            return;
        }

        commands.EndQuery( mRecording->mStatistics.GetPtr(), mRecording->mStatisticsRanges );
        mRecording->mStatisticsOpen = false;
        ++mRecording->mStatisticsRanges;
    }

    auto GpuQueryProfiler::BeginPass( renderer::rhi::ICommandList& commands, eastl::string_view name ) -> void {
        if ( !mRecording || !mRecording->mCaptureDetails || !mRecording->mTimestamps ) {
            return;
        }

        if ( mRecording->mPassActive ) {
            MKT_THROW_LOGIC_ERROR( "GPU profiling pass ranges must not overlap." );
        }

        if ( mRecording->mPassNames.size() >= kMaxPasses ) {
            mRecording->mPassActive = false;
            return;
        }

        const core::u32 index{ static_cast<core::u32>( mRecording->mPassNames.size() ) };
        mRecording->mPassNames.emplace_back( name.data(), name.size() );
        commands.WriteTimestamp( mRecording->mTimestamps.GetPtr(), 2 + index * 2 );
        mRecording->mPassActive = true;
    }

    auto GpuQueryProfiler::EndPass( renderer::rhi::ICommandList& commands ) -> void {
        if ( mRecording && mRecording->mPassActive ) {
            commands.WriteTimestamp( mRecording->mTimestamps.GetPtr(), 1 + static_cast<core::u32>( mRecording->mPassNames.size() ) * 2 );
            mRecording->mPassActive = false;
        }
    }

    auto GpuQueryProfiler::EndFrame( renderer::rhi::ICommandList& commands ) -> void {
        if ( !mRecording ) {
            return;
        }

        EndPass( commands );
        EndStatistics( commands );

        if ( mRecording->mStatisticsActive && mRecording->mStatisticsRanges ) {
            commands.Resolve( mRecording->mStatistics.GetPtr(), 0, mRecording->mStatisticsRanges );
        }
        else {
            mRecording->mStatisticsActive = false;
        }

        if ( mRecording->mTimestamps ) {
            commands.WriteTimestamp( mRecording->mTimestamps.GetPtr(), 1 );
            commands.Resolve( mRecording->mTimestamps.GetPtr(), 0, 2 + static_cast<core::u32>( mRecording->mPassNames.size() ) * 2 );
        }
    }

    auto GpuQueryProfiler::Submitted( core::u64 value ) -> void {
        if ( mRecording ) {
            mRecording->mCompletion = value;
            mRecording->mPending = true;
            mRecording = nullptr;
        }
    }
}// namespace mikoto::renderer
