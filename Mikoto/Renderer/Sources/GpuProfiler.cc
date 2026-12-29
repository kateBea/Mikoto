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

#include <mutex>

#include <EASTL/algorithm.h>
#include <EASTL/functional.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/string.h>
#include <EASTL/unordered_set.h>

#include <Core/Profiler.hh>

#include <Renderer/Core/GpuProfiler.hh>

namespace mikoto::renderer {
    using namespace core;

    static constexpr u32 kMaximumStamps{ 2048 };  /**< Per queue: a thousand passes. */
    static constexpr u32 kMaximumCounted{ 1024 }; /**< Passes with counters. */
    static constexpr u64 kRequestFrames{ 8 };     /**< A panel that draws at a lower rate keeps its passes. */
    static constexpr u64 kClockFrames{ 15 };      /**< Between two readings of the clocks. */
    static constexpr f64 kShortestWait{ 0.02 };   /**< Milliseconds. Shorter gaps are the work between two passes. */

    using GpuSpan = eastl::pair<f64, f64>;

    MKT_NODISCARD static auto GetQueueType( const GpuQueue queue ) -> rhi::QueueType {
        return queue == GpuQueue::eCompute ? rhi::QueueType::eCompute : rhi::QueueType::eGraphics;
    }

    // Spans without gaps or overlaps between them, in order.
    static auto MergeSpans( eastl::vector<GpuSpan> &spans ) -> void {
        eastl::sort( spans.begin(), spans.end() );
        usize count{};

        for ( const auto &span: spans ) {
            if ( count != 0 && span.first <= spans[count - 1].second ) {
                spans[count - 1].second = eastl::max( spans[count - 1].second, span.second );
            }
            else {
                spans[count++] = span;
            }
        }

        spans.resize( count );
    }

    // How much of a span lies in merged ones.
    MKT_NODISCARD static auto GetOverlap( const GpuSpan &span, const eastl::vector<GpuSpan> &merged ) -> f64 {
        auto other{ eastl::upper_bound( merged.begin(), merged.end(), span.first, []( const f64 begin, const GpuSpan &candidate ) {
            return begin < candidate.second;
        } ) };
        f64 overlap{};

        for ( ; other != merged.end() && other->first < span.second; ++other ) {
            overlap += eastl::min( span.second, other->second ) - eastl::max( span.first, other->first );
        }

        return overlap;
    }

    // What the graphics queue waited for: the compute pass that ended last before it went on.
    MKT_NODISCARD static auto FindAwaited( const GpuFrameCapture &capture, const f64 begin, const f64 end ) -> u32 {
        u32 awaited{ GpuScope::kNoParent };
        f64 latest{ begin };

        for ( u32 index{}; index < capture.mScopes.size(); ++index ) {
            const auto &scope{ capture.mScopes[index] };
            const auto done{ scope.mBegin + scope.mMilliseconds };

            if ( scope.mQueue == GpuQueue::eCompute && scope.mParent == GpuScope::kNoParent && done > latest && done <= end + kShortestWait ) {
                latest = done;
                awaited = index;
            }
        }

        return awaited;
    }

    // Everything before it is done, on the graphics card too, before anything after it begins.
    static auto WaitForWork( rhi::ICommandList &commands ) -> void {
        using Stages = rhi::PipelineStageFlagsBits;
        using Accesses = rhi::BarrierAccessFlagsBits;

        rhi::BarrierDescription barrier{};
        barrier.mMemory.push_back( {
            .mStageBefore = Stages::AllCommands,
            .mAccessBefore = Accesses::MemoryWrite,
            .mStageAfter = Stages::AllCommands,
            .mAccessAfter = Accesses::MemoryRead | Accesses::MemoryWrite,
        } );
        commands.SetBarrier( barrier );
    }

    auto KeepGpuName( const eastl::string_view name ) -> eastl::string_view {
        // Its nodes never move, and nothing is taken out again: there are only as many names as passes.
        static std::mutex mutex{};
        static eastl::unordered_set<eastl::string> names{};

        const std::lock_guard lock{ mutex };
        const auto found{ names.find_as( name, eastl::hash<eastl::string_view>{}, eastl::equal_to<>{} ) };
        const auto &kept{ found != names.end() ? *found : *names.insert( eastl::string{ name } ).first };

        return { kept.data(), kept.size() };
    }

    auto CompleteGpuCapture( GpuFrameCapture &capture ) -> void {
        eastl::array<eastl::vector<GpuSpan>, kGpuQueueCount> spans{};

        for ( auto &scope: capture.mScopes ) {
            scope.mSelf = scope.mMilliseconds;
        }

        for ( const auto &scope: capture.mScopes ) {
            if ( scope.mParent == GpuScope::kNoParent ) {
                spans[static_cast<usize>( scope.mQueue )].emplace_back( scope.mBegin, scope.mBegin + scope.mMilliseconds );
            }
            else {
                capture.mScopes[scope.mParent].mSelf -= scope.mMilliseconds;
            }
        }

        // Without passes the views are all there is to know about the graphics queue.
        if ( !capture.mHasPasses ) {
            for ( const auto &view: capture.mViews ) {
                spans[static_cast<usize>( GpuQueue::eGraphics )].emplace_back( view.mBegin, view.mBegin + view.mMilliseconds );
            }
        }

        // Passes on two queues overlap, so their sum is not the frame.
        for ( usize queue{}; queue < kGpuQueueCount; ++queue ) {
            MergeSpans( spans[queue] );
            capture.mBusy[queue] = 0.0;

            for ( const auto &[begin, end]: spans[queue] ) {
                capture.mBusy[queue] += end - begin;
            }
        }

        const auto &graphics{ spans[static_cast<usize>( GpuQueue::eGraphics )] };
        const auto &compute{ spans[static_cast<usize>( GpuQueue::eCompute )] };
        capture.mOverlap = 0.0;

        for ( const auto &span: compute ) {
            capture.mOverlap += GetOverlap( span, graphics );
        }

        capture.mWaits.clear();
        capture.mWaiting = 0.0;

        for ( usize index{ 1 }; index < graphics.size(); ++index ) {
            const auto begin{ graphics[index - 1].second };
            const auto end{ graphics[index].first };

            if ( end - begin > kShortestWait ) {
                capture.mWaits.push_back( {
                    .mBegin = begin,
                    .mMilliseconds = end - begin,
                    .mFor = FindAwaited( capture, begin, end ),
                } );
                capture.mWaiting += end - begin;
            }
        }

        for ( auto &scope: capture.mScopes ) {
            scope.mShared = GetOverlap( { scope.mBegin, scope.mBegin + scope.mMilliseconds }, scope.mQueue == GpuQueue::eGraphics ? compute : graphics );
        }
    }

    auto GpuFrameCapture::FindView( const u32 id ) const -> const GpuView * {
        const auto found{ eastl::find_if( mViews.begin(), mViews.end(), [id]( const GpuView &view ) {
            return view.mID == id;
        } ) };

        return found != mViews.end() ? &*found : nullptr;
    }

    GpuProfiler::GpuProfiler( rhi::IGpuDevice &device, const u32 framesInFlight )
        : mDevice{ MKT_ADDRESSOF( device ) },
          mIsSupported{ device.GetQueryCapabilities( rhi::QueryType::eTimestamp, rhi::QueueType::eGraphics ).mSupported },
          mSlots( framesInFlight ),
          mCaptures( kHistoryFrames ) {
    }

    // =================================================
    // Frames
    // =================================================

    auto GpuProfiler::BeginFrame( const u64 frame ) -> void {
        MKT_BEGIN_PROFILER();
        mFrame = frame;
        auto &slot{ mSlots[mFrame % mSlots.size()] };

        if ( slot.mIsSubmitted ) {
            Collect( slot );
        }

        for ( auto *stamps: { &slot.mStamps[0], &slot.mStamps[1], &slot.mCounters } ) {
            if ( stamps->mUsed != 0 ) {
                stamps->mPool->Reset( 0, stamps->mUsed );
                stamps->mUsed = 0;
            }
        }

        slot.mFrame = mFrame;
        slot.mViews.clear();
        slot.mScopes.clear();
        slot.mIsSubmitted = false;
        slot.mHasCounters = IsRequested( GpuDetail::eCounters );
        slot.mIsAlone = IsRequested( GpuDetail::eAlone );
        slot.mHasPasses = slot.mHasCounters || slot.mIsAlone || IsRequested( GpuDetail::ePasses );

        if ( slot.mHasPasses && mFrame % kClockFrames == 0 ) {
            mClocks = mDevice->GetClocks();
        }

        mOpenScopes.clear();
        mOpenView = kNothing;
        mRecording = mIsSupported ? &slot : nullptr;
    }

    auto GpuProfiler::EndFrame() -> void {
        if ( mRecording ) {
            mRecording->mIsSubmitted = true;
            mRecording = nullptr;
        }
    }

    // =================================================
    // Recording
    // =================================================

    auto GpuProfiler::AddView( const eastl::string_view name ) -> u32 {
        mViewNames.push_back( KeepGpuName( name ) );
        return static_cast<u32>( mViewNames.size() - 1 );
    }

    auto GpuProfiler::BeginView( rhi::ICommandList &commands, const u32 view ) -> void {
        if ( !mRecording || view >= mViewNames.size() ) {
            return;
        }

        mOpenView = static_cast<u32>( mRecording->mViews.size() );
        mRecording->mViews.push_back( { .mView = view, .mBegin = Stamp( commands ) } );
    }

    auto GpuProfiler::EndView( rhi::ICommandList &commands ) -> void {
        if ( mRecording && mOpenView != kNothing ) {
            mRecording->mViews[mOpenView].mEnd = Stamp( commands );
            mOpenView = kNothing;
        }
    }

    auto GpuProfiler::BeginScope( rhi::ICommandList &commands, const eastl::string_view name, const eastl::string_view group, const uint2 &size ) -> void {
        if ( !mRecording || !mRecording->mHasPasses || mOpenView == kNothing ) {
            return;
        }

        const u32 parent{ mOpenScopes.empty() ? GpuScope::kNoParent : mOpenScopes.back() };
        const bool isPass{ parent == GpuScope::kNoParent };

        if ( isPass && mRecording->mIsAlone ) {
            WaitForWork( commands );
        }

        ScopeRecord record{
            .mName = KeepGpuName( name ),
            .mGroup = isPass ? KeepGpuName( group ) : mRecording->mScopes[parent].mGroup,
            .mView = mRecording->mViews[mOpenView].mView,
            .mParent = parent,
            .mQueue = commands.GetQueueType() == rhi::QueueType::eCompute ? GpuQueue::eCompute : GpuQueue::eGraphics,
            .mBegin = Stamp( commands ),
            .mSize = size,
        };

        // A query of this kind can't lie in another one, so only passes have counters.
        if ( isPass && mRecording->mHasCounters && commands.GetQueueType() == rhi::QueueType::eGraphics ) {
            record.mCounters = TakeQuery( mRecording->mCounters, { .mType = rhi::QueryType::ePipelineStatistics, .mCount = kMaximumCounted } );

            if ( record.mCounters != kNothing ) {
                commands.BeginQuery( mRecording->mCounters.mPool.GetPtr(), record.mCounters );
            }
        }

        mOpenScopes.push_back( static_cast<u32>( mRecording->mScopes.size() ) );
        mRecording->mScopes.push_back( eastl::move( record ) );
    }

    auto GpuProfiler::EndScope( rhi::ICommandList &commands, const rhi::CommandListStatistics &work ) -> void {
        if ( !mRecording || mOpenScopes.empty() ) {
            return;
        }

        auto &record{ mRecording->mScopes[mOpenScopes.back()] };
        mOpenScopes.pop_back();

        if ( record.mCounters != kNothing ) {
            commands.EndQuery( mRecording->mCounters.mPool.GetPtr(), record.mCounters );
        }

        record.mEnd = Stamp( commands );
        record.mCommands = work;
    }

    auto GpuProfiler::Stamp( rhi::ICommandList &commands ) -> u32 {
        const auto type{ commands.GetQueueType() };

        if ( type != rhi::QueueType::eGraphics && type != rhi::QueueType::eCompute ) {
            return kNothing;
        }

        auto &stamps{ mRecording->mStamps[static_cast<usize>( type == rhi::QueueType::eCompute ? GpuQueue::eCompute : GpuQueue::eGraphics )] };
        const auto query{ TakeQuery( stamps, { .mType = rhi::QueryType::eTimestamp, .mQueue = type, .mCount = kMaximumStamps } ) };

        if ( query != kNothing ) {
            commands.WriteTimestamp( stamps.mPool.GetPtr(), query );
        }

        return query;
    }

    auto GpuProfiler::TakeQuery( QueueStamps &stamps, const rhi::QueryPoolDescription &description ) const -> u32 {
        if ( !stamps.mPool ) {
            stamps.mPool = mDevice->CreateQueryPool( description );
        }

        return stamps.mPool && stamps.mUsed < description.mCount ? stamps.mUsed++ : kNothing;
    }

    // =================================================
    // Results
    // =================================================

    auto GpuProfiler::ReadStamps( const Slot &slot, const GpuQueue queue, eastl::vector<f64> &moments ) const -> bool {
        constexpr f64 kMillisecondsPerNanosecond{ 1e-6 };
        const auto &stamps{ slot.mStamps[static_cast<usize>( queue )] };

        if ( stamps.mUsed == 0 ) {
            return true;
        }

        const auto clock{ mDevice->GetQueue( GetQueueType( queue ) )->GetTimestampCalibration() };
        eastl::vector<u64> ticks( stamps.mUsed );

        if ( !clock.IsValid() || !stamps.mPool->Read( 0, ticks ) ) {
            return false;
        }

        moments.reserve( ticks.size() );

        for ( const auto tick: ticks ) {
            moments.push_back( clock.GetNanoseconds( tick ) * kMillisecondsPerNanosecond );
        }

        return true;
    }

    auto GpuProfiler::Collect( Slot &slot ) -> void {
        MKT_BEGIN_PROFILER();
        eastl::array<eastl::vector<f64>, kGpuQueueCount> moments{};

        for ( usize queue{}; queue < kGpuQueueCount; ++queue ) {
            if ( !ReadStamps( slot, static_cast<GpuQueue>( queue ), moments[queue] ) ) {
                return;
            }
        }

        f64 first{ eastl::numeric_limits<f64>::max() };
        f64 last{ eastl::numeric_limits<f64>::lowest() };

        for ( const auto &queue: moments ) {
            for ( const auto moment: queue ) {
                first = eastl::min( first, moment );
                last = eastl::max( last, moment );
            }
        }

        if ( first > last ) {
            return;
        }

        auto &capture{ mCaptures[mCaptureCount % kHistoryFrames] };
        capture.mFrame = slot.mFrame;
        capture.mMilliseconds = last - first;
        capture.mHasPasses = slot.mHasPasses;
        capture.mIsAlone = slot.mIsAlone;
        capture.mClocks = mClocks;
        capture.mViews.clear();
        capture.mScopes.clear();
        capture.mCounters.clear();
        capture.mCounterMask = 0;

        // Some drivers finish a copy "before" it began: that is no time, not a huge one.
        const auto place{ [&]( auto &range, const GpuQueue queue, const u32 begin, const u32 end ) {
            const auto &stamps{ moments[static_cast<usize>( queue )] };

            if ( begin < stamps.size() && end < stamps.size() ) {
                range.mBegin = stamps[begin] - first;
                range.mMilliseconds = eastl::max( stamps[end] - stamps[begin], 0.0 );
            }
        } };

        for ( const auto &record: slot.mViews ) {
            auto &view{ capture.mViews.emplace_back( GpuView{ .mID = record.mView, .mName = mViewNames[record.mView] } ) };
            place( view, GpuQueue::eGraphics, record.mBegin, record.mEnd );
        }

        for ( const auto &record: slot.mScopes ) {
            auto &scope{ capture.mScopes.emplace_back( GpuScope{
                .mName = record.mName,
                .mGroup = record.mGroup,
                .mView = record.mView,
                .mParent = record.mParent,
                .mQueue = record.mQueue,
                .mSize = record.mSize,
                .mCommands = record.mCommands,
            } ) };
            place( scope, record.mQueue, record.mBegin, record.mEnd );
        }

        CompleteGpuCapture( capture );
        ReadCounters( slot, capture );
        ++mCaptureCount;
    }

    auto GpuProfiler::ReadCounters( const Slot &slot, GpuFrameCapture &capture ) const -> void {
        if ( slot.mCounters.mUsed == 0 ) {
            return;
        }

        const auto &pool{ slot.mCounters.mPool };
        const auto mask{ pool->GetDescription().mStatisticsMask };
        const usize valueCount{ rhi::GetValueCount( pool->GetDescription() ) };
        eastl::vector<u64> values( slot.mCounters.mUsed * valueCount );

        if ( !pool->Read( 0, values ) ) {
            return;
        }

        capture.mCounterMask = mask;
        capture.mCounters.resize( slot.mScopes.size() );

        for ( usize scope{}; scope < slot.mScopes.size(); ++scope ) {
            if ( slot.mScopes[scope].mCounters == kNothing ) {
                continue;
            }

            const auto *value{ values.data() + slot.mScopes[scope].mCounters * valueCount };

            for ( usize counter{}; counter < capture.mCounters[scope].size(); ++counter ) {
                if ( mask & ( u64{ 1 } << counter ) ) {
                    capture.mCounters[scope][counter] = *value++;
                }
            }
        }
    }

    auto GpuProfiler::Request( const GpuDetail detail ) -> void {
        mRequestedUntil[static_cast<usize>( detail )] = mFrame + kRequestFrames;
    }

    auto GpuProfiler::IsRequested( const GpuDetail detail ) const -> bool {
        return mFrame < mRequestedUntil[static_cast<usize>( detail )];
    }

    auto GpuProfiler::IsSupported() const -> bool {
        return mIsSupported;
    }

    auto GpuProfiler::IsMeasuringPasses() const -> bool {
        return mRecording && mRecording->mHasPasses;
    }

    auto GpuProfiler::IsMeasuringAlone() const -> bool {
        return mRecording && mRecording->mIsAlone;
    }

    auto GpuProfiler::GetCaptureCount() const -> u32 {
        return static_cast<u32>( eastl::min<u64>( mCaptureCount, kHistoryFrames ) );
    }

    auto GpuProfiler::GetCapture( const u32 age ) const -> const GpuFrameCapture & {
        static const GpuFrameCapture none{};
        return age < GetCaptureCount() ? mCaptures[( mCaptureCount - 1 - age ) % kHistoryFrames] : none;
    }

    auto GpuProfiler::GetViewName( const u32 view ) const -> eastl::string_view {
        return view < mViewNames.size() ? mViewNames[view] : eastl::string_view{};
    }

    auto GpuProfiler::GetViewMilliseconds( const u32 view ) const -> f64 {
        const auto *found{ GetCapture().FindView( view ) };
        return found ? found->mMilliseconds : 0.0;
    }
}// namespace mikoto::renderer
