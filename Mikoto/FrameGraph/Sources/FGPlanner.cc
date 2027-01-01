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

#include <ankerl/unordered_dense.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/sort.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <FrameGraph/FGPlanner.hh>

#include <Logging/Assert.hh>

namespace mikoto::graphics {

    // =================================================
    // Queues
    // =================================================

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
                schedule.mBatches[graphics].mStarts.push_back( core::as<core::u32>( schedule.mBatches.size() ) );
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

    // =================================================
    // The plan of a frame
    // =================================================

    auto FGPlanner::Plan( const FGExecutionPlan &compiled, const FGPassList &passes, FGResources &resources, const FGOptimizations optimizations ) -> FGFramePlan {
        MKT_BEGIN_PROFILER();

        FGFramePlan plan{};
        plan.mPasses.reserve( compiled.mOrder.size() );

        for ( const auto index: compiled.mOrder ) {
            plan.mPasses.push_back( MKT_ADDRESSOF( passes.Get( index ) ) );
        }

        // Batches widen the time in which a transient is needed, so they come before its memory.
        PlaceOnQueues( plan, compiled, resources, optimizations );

        // Before transients, too: a texture is in use from the first pass of its barrier group.
        GroupBarriers( plan, resources, optimizations );

        // Before any context looks up a texture of the GPU Device.
        PlaceTransients( plan, compiled.mVersion, resources, optimizations );

        // After the queues, since a read group stays on one, and after the memory, since only textures that exist take part.
        GroupReads( plan, resources, optimizations );

        return plan;
    }

    auto FGPlanner::GetScheduleCount() const -> core::u64 {
        return mScheduleCount;
    }

    auto FGPlanner::PlaceOnQueues( FGFramePlan &plan, const FGExecutionPlan &compiled, const FGResources &resources, const FGOptimizations optimizations ) -> void {
        MKT_BEGIN_PROFILER();

        // The batches depend on nothing but this input, so an unchanged one keeps the last batches.
        auto passes{ DescribePasses( plan, compiled, resources, optimizations ) };

        if ( mScheduleCount == 0 || passes != mPlannedPasses ) {
            FGBatchPlanner planner{ eastl::span<const FGPlanPass>{ passes.data(), passes.size() } };

            mPlannedSchedule = planner.Plan();
            mPlannedPasses = eastl::move( passes );
            ++mScheduleCount;
        }

        plan.mSchedule = mPlannedSchedule;
    }

    auto FGPlanner::DescribePasses( const FGFramePlan &plan, const FGExecutionPlan &compiled, const FGResources &resources,
        const FGOptimizations optimizations ) -> eastl::vector<FGPlanPass> {
        MKT_BEGIN_PROFILER();

        const auto passCount{ core::as<core::u32>( plan.mPasses.size() ) };
        eastl::vector<FGPlanPass> passes( passCount );

        const bool asyncCompute{ optimizations.Has( FGOptimizationBits::AsyncCompute ) };

        for ( core::u32 index{}; index < passCount; ++index ) {
            const auto &pass{ *plan.mPasses[index] };
            auto &description{ passes[index] };

            description.mExecutes = IsPassExecutable( pass );

            if ( !description.mExecutes ) {
                continue;
            }

            // Compute queues run dispatches, ray dispatches and copies of textures and buffers.
            bool computeEligible{ asyncCompute && pass.mQueue == rhi::QueueType::eCompute && IsComputeQueuePass( pass.mType ) };

            const auto track{ [&]( FGResourceHandle handle, const FGResourceTrack *usage ) {
                if ( usage ) {
                    for ( const auto stage: usage->mStages ) {
                        computeEligible = computeEligible && IsComputeQueueStage( stage );
                    }
                }

                // Views resolve to their storage, as barriers do.
                handle = resources.GetStorage( handle );

                // Acceleration structures, denoisers and inactive imports stay on graphics.
                const auto &resource{ resources.Get( handle ) };

                if ( ( resource.mType != FGResourceType::eTexture && resource.mType != FGResourceType::eBuffer ) || !resource.mResource ) {
                    computeEligible = false;
                }

                // What another graph wrote on the graphics queue this frame is only safe there.
                if ( resource.mSharedTexture || ( resource.mSharedBuffer && !resource.mSharedBuffer->mIsUnused ) ) {
                    computeEligible = false;
                }

                AddUnique( description.mResources, handle );
            } };

            for ( const auto &[handle, usage]: pass.mUses ) {
                track( handle, &usage );
            }

            for ( const auto &[handle, usage]: pass.mFrameUses ) {
                track( handle, &usage );
            }

            for ( const auto handle: pass.mUndeclaredUses ) {
                track( handle, nullptr );
            }

            description.mDependencies = compiled.mDependencies[index];

            if ( IsVideoPass( pass.mType ) ) {
                description.mQueue = pass.mQueue;
                description.mMustLeaveGraphics = true;
            }
            else if ( computeEligible ) {
                description.mQueue = rhi::QueueType::eCompute;
                description.mMayLeaveGraphics = true;
            }
        }

        return passes;
    }

    /**
     * Barrier groups ( the batches of Daxa's task graph ).
     *
     * Recording a pass's barriers just before it costs one barrier call per pass. Consecutive
     * passes that leave each other's resources alone need nothing between them: the barriers
     * of all of them are recorded in one call in front of the first.
     *
     * A pass joins the open group when every resource it uses is either new to the group or
     * read by both in the same layout. Anything else starts a new group: a write, another
     * layout, and a resource some pass binds without declaring it, whose state is unknown.
     *
     * Only passes recorded by a graphics batch are grouped. Passes on another queue record
     * into their own command list and keep their own barriers.
     */
    auto FGPlanner::GroupBarriers( FGFramePlan &plan, const FGResources &resources, const FGOptimizations optimizations ) -> void {
        MKT_BEGIN_PROFILER();

        const auto passCount{ core::as<core::u32>( plan.mPasses.size() ) };
        const bool mayGroup{ optimizations.Has( FGOptimizationBits::GroupBarriers ) };
        const auto &schedule{ plan.mSchedule };

        // Alone until it joins a group; passes on other queues and passes that do not execute stay so.
        plan.mBarrierGroups.resize( passCount );

        for ( core::u32 index{}; index < passCount; ++index ) {
            plan.mBarrierGroups[index] = FGBarrierGroup{ .mFirst = index, .mEnd = index + 1 };
        }

        // A use nothing can share.
        const FGBarrierHistory exclusive{ .mUsage = { .mAccess = rhi::BarrierAccessFlagsBits::MemoryWrite }, .mIsValid = true };

        // The uses of the group being built, by access history.
        ankerl::unordered_dense::map<const FGBarrierHistory *, FGBarrierHistory> groupUses{};

        for ( core::u32 batchIndex{}; batchIndex < schedule.mGraphicsBatchCount; ++batchIndex ) {
            const auto &batch{ schedule.mBatches[batchIndex] };
            bool isOpen{};
            core::u32 first{};

            for ( auto index{ batch.mBegin }; index < batch.mEnd; ++index ) {
                const auto &pass{ *plan.mPasses[index] };

                if ( !IsPassExecutable( pass ) || schedule.mBatchOfPass[index] != core::as<core::i32>( batchIndex ) ) {
                    continue;
                }

                const auto forEachUse{ [&]( const auto &visit ) {
                    ForEachPassUse( pass, [&]( FGResourceHandle handle, const FGResourceTrack &usage ) {
                        visit( resources.GetAccessHistory( handle ), GetUseScope( resources.Get( handle ).mType, usage ) );
                    } );

                    for ( const auto handle: pass.mUndeclaredUses ) {
                        visit( resources.GetAccessHistory( handle ), exclusive );
                    }
                } };

                bool joins{ mayGroup && isOpen };

                forEachUse( [&]( const FGBarrierHistory *history, const FGBarrierHistory &scope ) {
                    const auto used{ groupUses.find( history ) };

                    joins = joins && ( used == groupUses.end() || AreSharedReads( used->second, scope ) );
                } );

                if ( !joins ) {
                    groupUses.clear();
                    first = index;
                    isOpen = true;
                }

                // Two uses of one history by the same pass that cannot share stay exclusive.
                forEachUse( [&]( const FGBarrierHistory *history, const FGBarrierHistory &scope ) {
                    auto &used{ groupUses[history] };

                    used = used.mIsValid && !AreSharedReads( used, scope ) ? exclusive : scope;
                } );

                plan.mBarrierGroups[index].mFirst = first;
                plan.mBarrierGroups[first].mEnd = index + 1;
            }

            groupUses.clear();
        }
    }

    auto FGPlanner::PlaceTransients( const FGFramePlan &plan, const core::u64 orderVersion, FGResources &resources, const FGOptimizations optimizations ) -> void {
        MKT_BEGIN_PROFILER();

        auto &transients{ resources.GetTransients() };

        if ( transients.IsEmpty() ) {
            return;
        }

        transients.SetAliasingEnabled( optimizations.Has( FGOptimizationBits::ShareMemory ) );

        // Lifetimes span every pass in the frame order that declares or binds the
        // texture, executed or not, so enabling or culling a pass rarely re-places.
        ankerl::unordered_dense::map<FGResourceHandle, FGTransientLifetime> lifetimes{};

        // A use starts at the first pass of its barrier group, where the group's barriers are
        // recorded. The first barrier of a transient discards its memory, and the texture
        // that held that memory before must be done with it by then.
        const auto note{ [&]( FGResourceHandle handle, core::u32 passIndex ) {
            if ( transients.IsTransient( handle ) ) {
                lifetimes[handle].Include( plan.mBarrierGroups[passIndex].mFirst );
                lifetimes[handle].Include( passIndex );
            }
        } };

        for ( core::u32 passIndex{}; passIndex < plan.mPasses.size(); ++passIndex ) {
            const auto &pass{ *plan.mPasses[passIndex] };

            for ( const auto &[handle, usage]: pass.mUses ) {
                note( handle, passIndex );
            }

            for ( const auto &[handle, usage]: pass.mFrameUses ) {
                note( handle, passIndex );
            }

            for ( const auto handle: pass.mUndeclaredUses ) {
                note( handle, passIndex );
            }
        }

        // A batch on another queue may run anywhere between its two cuts of the frame order.
        for ( auto index{ plan.mSchedule.mGraphicsBatchCount }; index < plan.mSchedule.mBatches.size(); ++index ) {
            const auto &batch{ plan.mSchedule.mBatches[index] };

            for ( const auto handle: batch.mResources ) {
                if ( transients.IsTransient( handle ) ) {
                    lifetimes[handle].Include( batch.mBegin > 0 ? batch.mBegin - 1 : 0 );
                    lifetimes[handle].Include( batch.mEnd );
                }
            }
        }

        auto placed{ transients.Update( lifetimes, orderVersion ) };

        for ( auto &[handle, texture]: placed ) {
            // SetResource retires the old storage by fence.
            resources.SetResource( handle, eastl::move( texture ) );
        }
    }

    /**
     * Read groups ( resource timelines with look-ahead ).
     *
     * A barrier is recorded just before its pass, where only the past is known. After a
     * write, the first reader's barrier would then cover that reader alone, and every later
     * reader on another stage or with another read access would need a barrier of its own.
     * Walking the frame backwards gives each read the union of the reads that follow it up to
     * the next write. The first reader's barrier carries the whole union, so the later readers
     * find themselves covered ( IsBarrierRedundant ) and record nothing.
     *
     * A group ends at a write, at a change of layout, and at any pass off the graphics queue:
     * a barrier may only name stages its own queue runs.
     */
    auto FGPlanner::GroupReads( const FGFramePlan &plan, const FGResources &resources, const FGOptimizations optimizations ) -> void {
        MKT_BEGIN_PROFILER();

        // Groups still open while this walks the frame, by access history.
        ankerl::unordered_dense::map<const FGBarrierHistory *, FGBarrierHistory> openGroups{};
        const auto &schedule{ plan.mSchedule };

        for ( auto index{ core::as<core::u32>( plan.mPasses.size() ) }; index-- > 0; ) {
            auto &pass{ *plan.mPasses[index] };

            pass.mReadGroups.clear();

            if ( !IsPassExecutable( pass ) ) {
                continue;
            }

            const auto owner{ schedule.mBatchOfPass[index] };
            const bool mayGroup{ optimizations.Has( FGOptimizationBits::MergeReads ) && owner >= 0 &&
                                 schedule.mBatches[owner].mQueue == rhi::QueueType::eGraphics };

            // Only textures and buffers with storage take part; the key is the access history
            // their barriers read, which resources sharing storage share.
            const auto getHistory{ [&]( FGResourceHandle handle ) -> const FGBarrierHistory * {
                const auto &resource{ resources.Get( handle ) };
                const bool isGrouped{ ( resource.mType == FGResourceType::eTexture || resource.mType == FGResourceType::eBuffer ) && resource.mResource };

                return isGrouped ? &resource.GetBarrierHistory() : nullptr;
            } };

            // Writes first: they close the group of the later readers, also for this pass's own reads.
            eastl::fixed_vector<const FGBarrierHistory *, FGPass::kMaxResources> closed{};

            ForEachPassUse( pass, [&]( FGResourceHandle handle, const FGResourceTrack &usage ) {
                const auto *history{ getHistory( handle ) };

                if ( !history ) {
                    return;
                }

                const auto scope{ GetUseScope( resources.Get( handle ).mType, usage ) };

                if ( !mayGroup || ( scope.mUsage.mAccess & rhi::BarrierAccessFlagsBits::Writes ) ) {
                    openGroups.erase( history );
                    closed.push_back( history );
                }
            } );

            if ( !mayGroup ) {
                continue;
            }

            ForEachPassUse( pass, [&]( FGResourceHandle handle, const FGResourceTrack &usage ) {
                const auto *history{ getHistory( handle ) };

                if ( !history || eastl::find( closed.begin(), closed.end(), history ) != closed.end() ) {
                    return;
                }

                auto scope{ GetUseScope( resources.Get( handle ).mType, usage ) };

                if ( const auto open{ openGroups.find( history ) }; open != openGroups.end() && open->second.mUsage.mLayout == scope.mUsage.mLayout ) {
                    scope.mUsage.mStages |= open->second.mUsage.mStages;
                    scope.mUsage.mAccess |= open->second.mUsage.mAccess;
                }

                openGroups[history] = scope;
                pass.mReadGroups.emplace_back( handle, scope );
            } );
        }
    }

}// namespace mikoto::graphics
