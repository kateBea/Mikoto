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
#include <EASTL/array.h>
#include <EASTL/sort.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Assert.hh>

#include <Renderer/Core/FrameGraphBatches.hh>

namespace mikoto::renderer {

    // Every rhi::QueueType except eInvalid.
    static constexpr core::usize kQueueTypeCount{ 6 };

    static auto AddUnique( auto &values, auto value ) -> void {
        if ( eastl::find( values.begin(), values.end(), value ) == values.end() ) {
            values.push_back( value );
        }
    }

    auto FGSchedule::GetBatchCount( rhi::QueueType queue ) const -> core::u32 {
        core::u32 count{};

        for ( const auto &batch: mBatches ) {
            if ( batch.mQueue == queue ) {
                ++count;
            }
        }

        return count;
    }

    auto FGSchedule::GetPassCount( rhi::QueueType queue ) const -> core::u32 {
        core::u32 count{};

        for ( const auto &batch: mBatches ) {
            if ( batch.mQueue == queue ) {
                count += core::as<core::u32>( batch.mPasses.size() );
            }
        }

        return count;
    }

    FGBatchPlanner::FGBatchPlanner( eastl::span<const FGPlanPass> passes )
        : mPasses{ passes },
          mPassCount{ core::as<core::u32>( passes.size() ) } {
    }

    auto FGBatchPlanner::Plan() -> FGSchedule {
        MKT_BEGIN_PROFILER();

        mWindows.clear();
        mWindowOfPass.assign( mPassCount, -1 );

        ClassifyPasses();

        // Required work first: optional windows must never move it.
        PlaceRequired();
        PlaceOptional();
        DropIdleWindows();

        return BuildBatches();
    }

    auto FGBatchPlanner::ClassifyPasses() -> void {
        mRelated.assign( mPassCount, {} );

        // Passes sharing a resource are related, whatever their access.
        ankerl::unordered_dense::map<FGResourceHandle, eastl::vector<core::u32>> users{};

        for ( core::u32 index{}; index < mPassCount; ++index ) {
            if ( !mPasses[index].mExecutes ) {
                continue;
            }

            for ( const auto handle: mPasses[index].mResources ) {
                users[handle].push_back( index );
            }
        }

        for ( core::u32 index{}; index < mPassCount; ++index ) {
            const auto &pass{ mPasses[index] };

            if ( !pass.mExecutes ) {
                continue;
            }

            for ( const auto handle: pass.mResources ) {
                for ( const auto other: users[handle] ) {
                    if ( other != index ) {
                        mRelated[index].push_back( other );
                    }
                }
            }

            // Explicit edges relate both ends.
            for ( const auto dependency: pass.mDependencies ) {
                if ( dependency < index && mPasses[dependency].mExecutes ) {
                    mRelated[index].push_back( dependency );
                    mRelated[dependency].push_back( index );
                }
            }
        }

        for ( auto &related: mRelated ) {
            eastl::sort( related.begin(), related.end() );
            related.erase( eastl::unique( related.begin(), related.end() ), related.end() );
        }

        // Optional work sharing anything with required work stays on graphics, so
        // the required windows never depend on where optional passes end up.
        mCandidates.assign( mPassCount, false );

        for ( core::u32 index{}; index < mPassCount; ++index ) {
            const auto &pass{ mPasses[index] };

            if ( !pass.mExecutes ) {
                continue;
            }

            if ( pass.mMustLeaveGraphics ) {
                mCandidates[index] = true;
                continue;
            }

            if ( !pass.mMayLeaveGraphics ) {
                continue;
            }

            const bool nearRequired{ eastl::any_of( mRelated[index].begin(), mRelated[index].end(), [this]( core::u32 other ) {
                return mPasses[other].mMustLeaveGraphics;
            } ) };

            mCandidates[index] = !nearRequired;
        }

        mLastGraphics = -1;

        for ( core::u32 index{}; index < mPassCount; ++index ) {
            if ( mPasses[index].mExecutes && !mCandidates[index] ) {
                mLastGraphics = core::as<core::i32>( index );
            }
        }
    }

    auto FGBatchPlanner::FindBounds( core::u32 index, core::i32 own, core::i32 &producer, core::i32 &consumer ) const -> void {
        producer = -1;
        consumer = core::as<core::i32>( mPassCount );

        for ( const auto other: mRelated[index] ) {
            const auto window{ mWindowOfPass[other] };

            if ( other < index ) {
                if ( window >= 0 && window == own ) {
                    continue;
                }

                const auto bound{ window >= 0 ? core::as<core::i32>( mWindows[window].mConsumer ) : core::as<core::i32>( other ) };
                producer = eastl::max( producer, bound );
            }
            else if ( !mCandidates[other] ) {
                consumer = eastl::min( consumer, core::as<core::i32>( other ) );
            }
        }
    }

    auto FGBatchPlanner::ClampConsumer( core::u32 index, core::i32 consumer ) const -> core::i32 {
        if ( !mPasses[index].mMustLeaveGraphics ) {
            return eastl::min( consumer, mLastGraphics );
        }

        if ( consumer == core::as<core::i32>( mPassCount ) && mLastGraphics > core::as<core::i32>( index ) ) {
            return mLastGraphics;
        }

        return consumer;
    }

    auto FGBatchPlanner::TryJoin( core::u32 index, core::i32 open ) -> bool {
        if ( open < 0 || mWindows[open].mQueue != mPasses[index].mQueue ) {
            return false;
        }

        core::i32 producer{};
        core::i32 consumer{};
        FindBounds( index, open, producer, consumer );
        consumer = ClampConsumer( index, consumer );

        // Joining keeps members in frame order on the window's queue. The window must
        // still wait for nothing recorded after its first member.
        auto &window{ mWindows[open] };
        const auto position{ core::as<core::i32>( index ) };
        const auto windowProducer{ eastl::max( window.mProducer, producer ) };
        const auto windowConsumer{ eastl::min( core::as<core::i32>( window.mConsumer ), consumer ) };

        if ( position >= windowConsumer || producer >= core::as<core::i32>( window.mFirstPass ) || windowProducer + 1 >= windowConsumer ) {
            return false;
        }

        window.mProducer = windowProducer;
        window.mConsumer = core::as<core::u32>( windowConsumer );
        window.mPasses.push_back( index );
        mWindowOfPass[index] = open;

        return true;
    }

    auto FGBatchPlanner::OpenWindow( core::u32 index ) -> bool {
        core::i32 producer{};
        core::i32 consumer{};
        FindBounds( index, -1, producer, consumer );
        consumer = ClampConsumer( index, consumer );

        const auto position{ core::as<core::i32>( index ) };

        if ( producer >= position || consumer <= position ) {
            return false;
        }

        mWindowOfPass[index] = core::as<core::i32>( mWindows.size() );

        mWindows.push_back( Window{
            .mQueue = mPasses[index].mQueue,
            .mProducer = producer,
            .mConsumer = core::as<core::u32>( consumer ),
            .mFirstPass = index,
            .mPasses = { index },
            .mRequired = mPasses[index].mMustLeaveGraphics,
        } );

        return true;
    }

    auto FGBatchPlanner::PlaceRequired() -> void {
        eastl::array<core::i32, kQueueTypeCount> open{};
        open.fill( -1 );

        for ( core::u32 index{}; index < mPassCount; ++index ) {
            if ( !mCandidates[index] || !mPasses[index].mMustLeaveGraphics ) {
                continue;
            }

            auto &queueWindow{ open[static_cast<core::usize>( mPasses[index].mQueue )] };

            if ( TryJoin( index, queueWindow ) ) {
                continue;
            }

            if ( !OpenWindow( index ) ) {
                MKT_THROW_RUNTIME_ERROR( "Frame graph cannot place a pass that must run off the graphics queue; "
                                         "its producers and consumers leave no window for it." );
            }

            queueWindow = core::as<core::i32>( mWindows.size() - 1 );
        }
    }

    auto FGBatchPlanner::PlaceOptional() -> void {
        eastl::array<core::i32, kQueueTypeCount> open{};
        open.fill( -1 );

        for ( core::u32 index{}; index < mPassCount; ++index ) {
            if ( !mCandidates[index] || mPasses[index].mMustLeaveGraphics ) {
                continue;
            }

            auto &queueWindow{ open[static_cast<core::usize>( mPasses[index].mQueue )] };

            if ( TryJoin( index, queueWindow ) ) {
                continue;
            }

            if ( OpenWindow( index ) ) {
                queueWindow = core::as<core::i32>( mWindows.size() - 1 );
                continue;
            }

            // Stays on graphics: every window it touches must hand back before it runs.
            mCandidates[index] = false;
            mLastGraphics = eastl::max( mLastGraphics, core::as<core::i32>( index ) );

            for ( const auto other: mRelated[index] ) {
                const auto window{ mWindowOfPass[other] };

                if ( other < index && window >= 0 && mWindows[window].mConsumer > index ) {
                    mWindows[window].mConsumer = index;
                }
            }
        }
    }

    auto FGBatchPlanner::DropIdleWindows() -> void {
        // An optional window with no graphics pass between its cuts only adds a queue
        // round trip. Demoting one never breaks another: related windows are ordered
        // by their cuts. Required windows always stay.
        eastl::vector<core::i32> remap( mWindows.size(), -1 );
        eastl::vector<Window> kept{};

        for ( core::u32 windowIndex{}; windowIndex < mWindows.size(); ++windowIndex ) {
            auto &window{ mWindows[windowIndex] };
            bool overlaps{ window.mRequired };

            for ( auto index{ core::as<core::u32>( window.mProducer + 1 ) }; !overlaps && index < window.mConsumer; ++index ) {
                overlaps = mPasses[index].mExecutes && mWindowOfPass[index] < 0;
            }

            if ( !overlaps ) {
                for ( const auto pass: window.mPasses ) {
                    mWindowOfPass[pass] = -1;
                }

                continue;
            }

            remap[windowIndex] = core::as<core::i32>( kept.size() );
            kept.push_back( eastl::move( window ) );
        }

        for ( auto &window: mWindowOfPass ) {
            if ( window >= 0 ) {
                window = remap[window];
            }
        }

        mWindows = eastl::move( kept );
    }

    auto FGBatchPlanner::BuildBatches() const -> FGSchedule {
        FGSchedule schedule{};

        // Graphics splits after each window's producer and before each window's consumer.
        eastl::vector<core::u32> cuts{};

        for ( const auto &window: mWindows ) {
            cuts.push_back( core::as<core::u32>( window.mProducer + 1 ) );
            cuts.push_back( window.mConsumer );
        }

        eastl::sort( cuts.begin(), cuts.end() );
        cuts.erase( eastl::unique( cuts.begin(), cuts.end() ), cuts.end() );

        const auto addGraphics{ [&schedule]( core::u32 begin, core::u32 end ) {
            schedule.mBatches.push_back( FGBatch{
                .mQueue = rhi::QueueType::eGraphics,
                .mBegin = begin,
                .mEnd = end,
            } );
        } };

        core::u32 begin{};

        // A cut at zero gives an empty first batch that only hands resources over, and a
        // cut at the pass count an empty last batch that only takes them back.
        for ( const auto cut: cuts ) {
            addGraphics( begin, cut );
            begin = cut;
        }

        addGraphics( begin, mPassCount );
        schedule.mGraphicsBatchCount = core::as<core::u32>( schedule.mBatches.size() );

        schedule.mBatchOfPass.assign( mPassCount, -1 );

        for ( core::u32 graphics{}; graphics < schedule.mGraphicsBatchCount; ++graphics ) {
            const auto &batch{ schedule.mBatches[graphics] };

            for ( auto index{ batch.mBegin }; index < batch.mEnd; ++index ) {
                schedule.mBatchOfPass[index] = core::as<core::i32>( graphics );
            }
        }

        // Other batches in the order graphics hands them their resources: by producer
        // cut, then by window. Their timeline values then rise in submission order.
        eastl::vector<bool> placed( mWindows.size(), false );

        for ( core::u32 graphics{}; graphics < schedule.mGraphicsBatchCount; ++graphics ) {
            const auto end{ schedule.mBatches[graphics].mEnd };

            for ( core::u32 windowIndex{}; windowIndex < mWindows.size(); ++windowIndex ) {
                const auto &window{ mWindows[windowIndex] };
                const auto start{ core::as<core::u32>( window.mProducer + 1 ) };

                if ( placed[windowIndex] || start != end ) {
                    continue;
                }

                placed[windowIndex] = true;

                FGBatch batch{
                    .mQueue = window.mQueue,
                    .mBegin = start,
                    .mEnd = window.mConsumer,
                    .mPasses = window.mPasses,
                };

                for ( const auto pass: window.mPasses ) {
                    for ( const auto handle: mPasses[pass].mResources ) {
                        AddUnique( batch.mResources, handle );
                    }

                    schedule.mBatchOfPass[pass] = core::as<core::i32>( schedule.mBatches.size() );
                }

                batch.mWaits.push_back( graphics );
                schedule.mBatches.push_back( eastl::move( batch ) );
            }
        }

        // The graphics batch starting where a batch ends waits for it.
        for ( auto index{ schedule.mGraphicsBatchCount }; index < schedule.mBatches.size(); ++index ) {
            bool returned{};

            for ( core::u32 graphics{}; graphics < schedule.mGraphicsBatchCount; ++graphics ) {
                if ( schedule.mBatches[graphics].mBegin == schedule.mBatches[index].mEnd ) {
                    schedule.mBatches[graphics].mWaits.push_back( index );
                    returned = true;
                    break;
                }
            }

            MKT_ASSERT( returned, "A frame graph batch must return to a later graphics batch." );
        }

        return schedule;
    }
}// namespace mikoto::renderer
