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

#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/hash_map.h>
#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Renderer/Core/GpuProfileSummary.hh>

namespace mikoto::renderer {
    using namespace core;

    static constexpr f64 kSlowShare{ 0.95 };
    static constexpr f32 kClockTolerance{ 1.05f }; /**< Clocks always move a little. */

    // Apart from each other also with a color vision deficiency; the names tell them apart anyway.
    static constexpr float3 kGroupColors[]{
        { .35f, .70f, .90f },
        { .90f, .62f, .00f },
        { .20f, .76f, .56f },
        { .94f, .89f, .26f },
        { .45f, .56f, .95f },
        { .90f, .46f, .28f },
        { .85f, .55f, .78f },
        { .72f, .74f, .78f },
    };

    // A pass or a group while the frames are added up. Names are kept once ( KeepGpuName ), so
    // their addresses tell them apart.
    struct Accumulator {
        eastl::string_view mName{};
        GpuQueue mQueue{ GpuQueue::eGraphics };

        u32 mGroup{};
        u32 mDepth{};
        eastl::vector<u32> mParts{};

        eastl::vector<f64> mMilliseconds{}; /**< By frame. */
        u32 mFrames{};
        u32 mLastFrame{ ~u32{} };

        rhi::CommandListStatistics mCommands{};

        auto Add( const u32 frame, const usize frameCount, const f64 milliseconds ) -> void {
            mMilliseconds.resize( frameCount );
            mMilliseconds[frame] += milliseconds;
            mFrames += mLastFrame != frame ? 1u : 0u;
            mLastFrame = frame;
        }

        MKT_NODISCARD auto GetTiming() -> GpuTiming {
            auto timing{ GetGpuTiming( mMilliseconds ) };
            timing.mFrames = mFrames;
            return timing;
        }
    };

    struct AccumulatorKey {
        const char *mName{};
        u32 mOwner{}; /**< What it lies in: a group, or another pass. */
        GpuQueue mQueue{ GpuQueue::eGraphics };

        MKT_NODISCARD auto operator==( const AccumulatorKey &other ) const -> bool = default;
    };

    struct AccumulatorHash {
        MKT_NODISCARD auto operator()( const AccumulatorKey &key ) const -> usize {
            constexpr usize kPrime{ 0x100000001b3 };
            return ( ( reinterpret_cast<usize>( key.mName ) * kPrime ) ^ key.mOwner ) * kPrime ^ static_cast<usize>( key.mQueue );
        }
    };

    using AccumulatorIndices = eastl::hash_map<AccumulatorKey, u32, AccumulatorHash>;

    static auto FindOrAdd( eastl::vector<Accumulator> &list, AccumulatorIndices &indices, const AccumulatorKey &key, const eastl::string_view name ) -> u32 {
        const auto [entry, isNew]{ indices.try_emplace( key, static_cast<u32>( list.size() ) ) };

        if ( isNew ) {
            list.push_back( { .mName = name, .mQueue = key.mQueue } );
        }

        return entry->second;
    }

    // A pass, then its parts.
    static auto AppendPass( eastl::vector<Accumulator> &passes, const u32 index, eastl::vector<GpuPassSummary> &list ) -> void {
        auto &pass{ passes[index] };
        list.push_back( {
            .mName = pass.mName,
            .mTiming = pass.GetTiming(),
            .mDepth = pass.mDepth,
            .mCommands = pass.mCommands,
        } );

        for ( const auto part: pass.mParts ) {
            AppendPass( passes, part, list );
        }
    }

    auto GetGpuTiming( const eastl::span<f64> milliseconds ) -> GpuTiming {
        if ( milliseconds.empty() ) {
            return {};
        }

        eastl::sort( milliseconds.begin(), milliseconds.end() );
        const auto last{ milliseconds.size() - 1 };

        return GpuTiming{
            .mMedian = milliseconds[last / 2],
            .mSlow = milliseconds[static_cast<usize>( static_cast<f64>( last ) * kSlowShare )],
            .mWorst = milliseconds[last],
            .mFrames = static_cast<u32>( milliseconds.size() ),
        };
    }

    auto GetGpuNoise( const GpuTiming &first, const GpuTiming &second ) -> f64 {
        constexpr f64 kSmallest{ .01 };      // Milliseconds: about what a timestamp is worth.
        constexpr f64 kSmallestShare{ .01 }; // Of the time itself: what drifts slower than the frames measured.
        constexpr f64 kSlowDeviations{ 1.645 };  // From the middle to nineteen of twenty.
        constexpr f64 kMedianError{ 1.253 };     // Of a middle value, against that of a mean.
        constexpr f64 kConfidence{ 2.0 };

        const auto getVariance{ []( const GpuTiming &timing ) {
            const auto deviation{ ( timing.mSlow - timing.mMedian ) / kSlowDeviations * kMedianError };
            return deviation * deviation / static_cast<f64>( eastl::max( timing.mFrames, 1u ) );
        } };

        return eastl::max( { kSmallest, kSmallestShare * eastl::max( first.mMedian, second.mMedian ),
            kConfidence * std::sqrt( getVariance( first ) + getVariance( second ) ) } );
    }

    auto HasClockMoved( const f32 lowest, const f32 highest ) -> bool {
        return lowest > 0.0f && highest > lowest * kClockTolerance;
    }

    auto GetGpuGroupColor( const eastl::string_view group ) -> float3 {
        return kGroupColors[eastl::hash<eastl::string_view>{}( group ) % eastl::size( kGroupColors )];
    }

    auto GetNewestGpuCaptures( const GpuProfiler &profiler, const u32 count ) -> eastl::vector<const GpuFrameCapture *> {
        eastl::vector<const GpuFrameCapture *> captures( eastl::min( count, profiler.GetCaptureCount() ) );

        for ( u32 age{}; age < captures.size(); ++age ) {
            captures[age] = MKT_ADDRESSOF( profiler.GetCapture( age ) );
        }

        return captures;
    }

    auto SummarizeGpuProfile( const eastl::span<const GpuFrameCapture *const> captures, const u32 view ) -> GpuProfileSummary {
        MKT_BEGIN_PROFILER();

        GpuProfileSummary summary{ .mFrameCount = static_cast<u32>( captures.size() ) };
        eastl::vector<f64> frames{};
        eastl::vector<f64> overlaps{};
        eastl::vector<f64> waits{};
        eastl::array<eastl::vector<f64>, kGpuQueueCount> busy{};

        eastl::vector<Accumulator> groups{};
        eastl::vector<Accumulator> passes{};
        AccumulatorIndices groupIndices{};
        AccumulatorIndices passIndices{};
        eastl::vector<u32> entries{};// The pass of each of a capture's scopes.

        const auto detailed{ static_cast<usize>( eastl::count_if( captures.begin(), captures.end(), []( const auto *capture ) {
            return capture->mHasPasses;
        } ) ) };
        u32 frame{};

        // Oldest first, so the newest commands stay.
        for ( auto entry{ captures.rbegin() }; entry != captures.rend(); ++entry ) {
            const auto &capture{ **entry };
            const auto *measured{ capture.FindView( view ) };
            frames.push_back( view == GpuView::kNone ? capture.mMilliseconds : measured ? measured->mMilliseconds : 0.0 );
            overlaps.push_back( capture.mOverlap );
            waits.push_back( capture.mWaiting );
            summary.mIsAlone = capture.mIsAlone;

            if ( const auto clock{ capture.mClocks.mCore }; clock > 0.0f ) {
                summary.mLowestClock = summary.mLowestClock > 0.0f ? eastl::min( summary.mLowestClock, clock ) : clock;
                summary.mHighestClock = eastl::max( summary.mHighestClock, clock );
            }

            for ( usize queue{}; queue < kGpuQueueCount; ++queue ) {
                busy[queue].push_back( capture.mBusy[queue] );
            }

            if ( !capture.mHasPasses ) {
                continue;
            }

            entries.assign( capture.mScopes.size(), 0 );

            for ( u32 index{}; index < capture.mScopes.size(); ++index ) {
                const auto &scope{ capture.mScopes[index] };

                if ( view != GpuView::kNone && scope.mView != view ) {
                    continue;
                }

                // Work that names no group is one of its view's.
                const auto *owner{ capture.FindView( scope.mView ) };
                const auto groupName{ scope.mGroup.empty() && owner ? owner->mName : scope.mGroup };
                const auto group{ FindOrAdd( groups, groupIndices, { .mName = groupName.data(), .mQueue = scope.mQueue }, groupName ) };
                const bool isPart{ scope.mParent != GpuScope::kNoParent };
                const auto parent{ isPart ? entries[scope.mParent] : 0u };

                // Above any group's number, so a part never meets a pass of the same name.
                constexpr u32 kPartOwner{ 0x80000000u };
                const auto known{ passes.size() };
                entries[index] = FindOrAdd( passes, passIndices, { scope.mName.data(), isPart ? kPartOwner | parent : group, scope.mQueue }, scope.mName );

                if ( isPart && passes.size() != known ) {
                    passes[parent].mParts.push_back( entries[index] );
                }

                auto &pass{ passes[entries[index]] };
                pass.mGroup = group;
                pass.mDepth = isPart ? passes[parent].mDepth + 1 : 0;
                pass.mCommands = scope.mCommands;
                pass.Add( frame, detailed, scope.mMilliseconds );

                if ( !isPart ) {
                    groups[group].Add( frame, detailed, scope.mMilliseconds );
                }
            }

            // Presenting has no passes: the view itself is all there is.
            for ( const auto &part: capture.mViews ) {
                const bool hasScopes{ eastl::any_of( capture.mScopes.begin(), capture.mScopes.end(), [&part]( const GpuScope &scope ) {
                    return scope.mView == part.mID;
                } ) };

                if ( !hasScopes && ( view == GpuView::kNone || view == part.mID ) ) {
                    groups[FindOrAdd( groups, groupIndices, { .mName = part.mName.data() }, part.mName )].Add( frame, detailed, part.mMilliseconds );
                }
            }

            ++frame;
        }

        summary.mFrame = GetGpuTiming( frames );
        summary.mOverlap = GetGpuTiming( overlaps );
        summary.mWaiting = GetGpuTiming( waits );

        for ( usize queue{}; queue < kGpuQueueCount; ++queue ) {
            summary.mBusy[queue] = GetGpuTiming( busy[queue] );
        }

        for ( auto &group: groups ) {
            summary.mGroups.push_back( { .mName = group.mName, .mQueue = group.mQueue, .mTiming = group.GetTiming() } );
        }

        for ( u32 index{}; index < passes.size(); ++index ) {
            if ( passes[index].mDepth == 0 ) {
                AppendPass( passes, index, summary.mGroups[passes[index].mGroup].mPasses );
            }
        }

        return summary;
    }
}// namespace mikoto::renderer
