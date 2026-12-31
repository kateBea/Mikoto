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

// =================================================
// Frame graph execution.
//
// Every frame runs the same pipeline:
//   1. resolve imports and refresh per-frame declarations (frame order, culling);
//   2. plan the batches: each pass gets a queue, and the frame order is split into
//      one submission per queue segment (FGBatchPlanner);
//   3. give every batch its command list and timeline value (FGTaskRecorder);
//   4. group the passes that share one barrier call, place transients, then record:
//      graphics walks the frame order, and every other batch takes its resources at
//      its start and returns them at its end;
//   5. submit through the scheduler, which orders the batches by their fences.
//
// Ownership crosses queues with the RHI's Release/AcquireResource pairs:
// https://docs.vulkan.org/spec/latest/chapters/synchronization.html#synchronization-queue-transfers
// =================================================

#include <EASTL/algorithm.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Timer.hh>
#include <Core/Types.hh>

#include <Logging/Assert.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraphPassRecording.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphBarriers.hh>
#include <Renderer/Core/RenderSystem.hh>

namespace mikoto::renderer {

    // Stages a compute queue executes: the dispatch itself and its inputs.
    static auto IsComputeQueueStage( FGPipelineStage stage ) -> bool {
        switch ( stage ) {
            case FGPipelineStage::eComputeShader:
            case FGPipelineStage::eRayTracingShader:
            case FGPipelineStage::eConstantBuffer:
            case FGPipelineStage::eIndirectArgument:
            case FGPipelineStage::eCopy:
                return true;
            default:
                return false;
        }
    }

    // Records one release/acquire pair; the batch timelines order the two queues.
    static auto HandOff( FGResource &resource, const FGBarrierHistory &before, const FGBarrierHistory &after,
        rhi::ICommandList &source, rhi::IQueue *sourceQueue,
        rhi::ICommandList &destination, rhi::IQueue *destinationQueue ) -> void {
        if ( resource.mType == FGResourceType::eTexture ) {
            const auto barrier{ rhi::TextureBarrierDescription{}
                .SetTexture( core::checked_cast<rhi::ITexture *>( resource.mResource.GetPtr() ) )
                .SetBeforeLayout( before.mLayout )
                .SetBeforeStage( before.mStages )
                .SetBeforeAccess( before.mAccess )
                .SetAfterLayout( after.mLayout )
                .SetAfterStage( after.mStages )
                .SetAfterAccess( after.mAccess ) };

            source.ReleaseResource( barrier, destinationQueue );
            destination.AcquireResource( barrier, sourceQueue );
            return;
        }

        const auto barrier{ rhi::BufferBarrierDescription{}
            .SetBuffer( core::checked_cast<rhi::IBuffer *>( resource.mResource.GetPtr() ) )
            .SetBeforeStage( before.mStages )
            .SetBeforeAccess( before.mAccess )
            .SetAfterStage( after.mStages )
            .SetAfterAccess( after.mAccess ) };

        source.ReleaseResource( barrier, destinationQueue );
        destination.AcquireResource( barrier, sourceQueue );
    }

    // The most recent scope: this recording's barriers, else graph history.
    static auto GetCurrentScope( FGResource &resource, const rhi::ICommandList &commands ) -> FGBarrierHistory {
        auto scope{ resource.GetBarrierHistory() };
        const auto *object{ core::checked_cast<rhi::DeviceObject *>( resource.mResource.GetPtr() ) };

        if ( const auto recorded{ commands.GetResourceUsage( object ) } ) {
            scope = FGBarrierHistory{
                .mStages = recorded->mStages,
                .mAccess = recorded->mAccess,
                .mLayout = recorded->mLayout,
                .mIsValid = true,
            };
        }

        return scope;
    }

    // Contents worth transferring: a recorded use, and a known layout for textures.
    static auto HasTransferableContents( const FGResource &resource, const FGBarrierHistory &scope ) -> bool {
        if ( !scope.mIsValid ) {
            return false;
        }

        return resource.mType != FGResourceType::eTexture || scope.mLayout != rhi::TextureLayoutBits::Unknown;
    }

    static auto AddUnique( eastl::vector<FGResourceHandle> &handles, FGResourceHandle handle ) -> void {
        if ( eastl::find( handles.begin(), handles.end(), handle ) == handles.end() ) {
            handles.push_back( handle );
        }
    }

    auto FrameGraph::Execute() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mExecutionPlan ) {
            MKT_THROW_RUNTIME_ERROR( "Frame graph must be compiled before execution." );
        }

        core::Timer timer{ false };
        auto lap{ [&timer, elapsed = core::f64{}]() mutable {
            const auto now{ timer.GetCurrentProgress( core::TimeUnit::eMilliseconds ) };
            const auto milliseconds{ now - elapsed };
            elapsed = now;
            return milliseconds;
        } };

        mExecutedPassCount = 0;
        mRecordedThisFrame = false;
        mLastFrame = RenderSystem::Get()->GetFrameIndex();
        mObserver = mFlags.Has( FrameGraphFlagsBits::EnableHooks ) ? RenderSystem::Get()->GetFrameGraphs().GetObserver( *this ) : nullptr;

        // Nothing may run beside a pass that is measured alone.
        if ( const bool isAlone{ mGpuProfiler && mGpuProfiler->IsMeasuringAlone() }; isAlone != mIsMeasuredAlone ) {
            mIsMeasuredAlone = isAlone;
            mFrameOrderDirty = true;
        }

        // Resolve once before declarations inspect concrete addresses or recording
        // starts. No renderer-side slot rebinding or pipeline recompilation is needed.
        mResourceManager->ResolveImports();
        PrepareFrameResources();
        FindIdlePasses();

        // Batches widen transient lifetimes, so plan them before placing transients. The plan
        // depends on nothing but its input, so an unchanged input keeps the last plan.
        auto passes{ GetPlanPasses() };

        if ( !mHasPlan || passes != mPlannedPasses ) {
            FGBatchPlanner planner{ eastl::span<const FGPlanPass>{ passes.data(), passes.size() } };

            mPlannedSchedule = planner.Plan();
            mPlannedPasses = eastl::move( passes );
            mHasPlan = true;
            ++mPlanVersion;
        }

        // Assign gives this frame's command lists and timeline values to a copy of the plan.
        mSchedule = mPlannedSchedule;
        mRecorder->Assign( mSchedule );

        // Before transients: a texture is in use from the first pass of its barrier group.
        PlanBarrierGroups();

        // After the frame order is final and before any context caches a native texture.
        UpdateTransientResources();

        // After the schedule: a read group stays on one queue.
        PlanReadGroups();

        for ( auto &[name, node]: mNodeControl->mNodes ) {
            node.mHasRecorded = false;

            if ( auto *statistics{ mFlags.Has( FrameGraphFlagsBits::EnableStatistics ) ? mStatisticsManager->GetNode( name ) : nullptr } ) {
                statistics->mCommands = {};
                statistics->mDrawCallCount = 0;
                statistics->mDispatchCallCount = 0;
            }
        }

        mPlanMilliseconds = lap();
        RecordBatches();

        mRecordMilliseconds = lap();
        SubmitBatches();
        
        mSubmitMilliseconds = lap();
        ApplyTextureSwaps();

        // A pass bound a resource it never declared. Order and cull again from the next
        // frame on, so that resource's producers are kept and stay ahead of the pass.
        if ( GetUndeclaredUseCount() != mUndeclaredUseCount ) {
            mFrameOrderDirty = true;
        }
    }

    // Everything after this ( the plan, barrier and read groups, transient memory ) sees only the
    // passes that record something.
    auto FrameGraph::FindIdlePasses() -> void {
        MKT_BEGIN_PROFILER();

        mIdlePassCount = 0;

        for ( auto *pass: mFramePasses ) {
            if ( !pass->mRunsWhen || !pass->mIsAlive || pass->mIsCulled ) {
                continue;
            }

            pass->mHasWork = pass->mRunsWhen();
            mIdlePassCount += pass->mHasWork ? 0u : 1u;
        }
    }

    auto FrameGraph::IsPassExecutable( const FrameGraphPass &pass ) const -> bool {
        if ( !pass.mIsAlive || pass.mIsCulled || !pass.mHasWork ) {
            return false;
        }

        // A video pass declares its decode work every frame; without any, it has nothing to record.
        if ( IsVideoPass( pass.mType ) ) {
            return !pass.mResourceUsages.empty() || !pass.mFrameResourceUsages.empty();
        }

        return true;
    }

    auto FrameGraph::GetPlanPasses() const -> eastl::vector<FGPlanPass> {
        MKT_BEGIN_PROFILER();

        const auto passCount{ core::as<core::u32>( mFramePassOrder.size() ) };
        eastl::vector<FGPlanPass> passes( passCount );

        const bool asyncCompute{ IsAsyncComputeActive() };

        for ( core::u32 index{}; index < passCount; ++index ) {
            const auto &pass{ *mFramePasses[index] };
            auto &plan{ passes[index] };

            plan.mExecutes = IsPassExecutable( pass );

            if ( !plan.mExecutes ) {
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
                if ( const auto storage{ mNodeControl->mTextureStorage.find( handle ) }; storage != mNodeControl->mTextureStorage.end() ) {
                    handle = storage->second;
                }

                // Acceleration structures, denoisers and inactive imports stay on graphics.
                const auto &resource{ mResourceManager->Get( handle ) };

                if ( ( resource.mType != FGResourceType::eTexture && resource.mType != FGResourceType::eBuffer ) || !resource.mResource ) {
                    computeEligible = false;
                }

                // What another graph wrote on the graphics queue this frame is only safe there.
                if ( resource.mSharedTexture || ( resource.mSharedBuffer && !resource.mSharedBuffer->mIsUnused ) ) {
                    computeEligible = false;
                }

                AddUnique( plan.mResources, handle );
            } };

            for ( const auto &[handle, usage]: pass.mResourceUsages ) {
                track( handle, &usage );
            }

            for ( const auto &[handle, usage]: pass.mFrameResourceUsages ) {
                track( handle, &usage );
            }

            for ( const auto handle: pass.mUndeclaredUses ) {
                track( handle, nullptr );
            }

            plan.mDependencies.assign( mFrameDependencies[index].begin(), mFrameDependencies[index].end() );

            if ( IsVideoPass( pass.mType ) ) {
                plan.mQueue = pass.mQueue;
                plan.mMustLeaveGraphics = true;
            }
            else if ( computeEligible ) {
                plan.mQueue = rhi::QueueType::eCompute;
                plan.mMayLeaveGraphics = true;
            }
        }

        return passes;
    }

    auto FrameGraph::GetAccessHistory( FGResourceHandle handle ) const -> const FGBarrierHistory * {
        if ( const auto storage{ mNodeControl->mTextureStorage.find( handle ) }; storage != mNodeControl->mTextureStorage.end() ) {
            handle = storage->second;
        }

        return &mResourceManager->Get( handle ).GetBarrierHistory();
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
    auto FrameGraph::PlanBarrierGroups() -> void {
        MKT_BEGIN_PROFILER();

        const auto passCount{ core::as<core::u32>( mFramePassOrder.size() ) };

        // Alone until it joins a group; passes on other queues and passes that do not execute stay so.
        mBarrierGroups.resize( passCount );

        for ( core::u32 index{}; index < passCount; ++index ) {
            mBarrierGroups[index] = BarrierGroup{ .mFirst = index, .mEnd = index + 1 };
        }

        // A use nothing can share.
        const FGBarrierHistory exclusive{ .mAccess = rhi::BarrierAccessFlagsBits::MemoryWrite, .mIsValid = true };

        for ( core::u32 batchIndex{}; batchIndex < mSchedule.mGraphicsBatchCount; ++batchIndex ) {
            const auto &batch{ mSchedule.mBatches[batchIndex] };
            bool isOpen{};
            core::u32 first{};

            for ( auto index{ batch.mBegin }; index < batch.mEnd; ++index ) {
                const auto &pass{ *mFramePasses[index] };

                if ( !IsPassExecutable( pass ) || mSchedule.mBatchOfPass[index] != core::as<core::i32>( batchIndex ) ) {
                    continue;
                }

                const auto forEachUse{ [&]( const auto &visit ) {
                    ForEachPassUse( pass, [&]( FGResourceHandle handle, const FGResourceTrack &usage ) {
                        visit( GetAccessHistory( handle ), GetUseScope( mResourceManager->Get( handle ).mType, usage ) );
                    } );

                    for ( const auto handle: pass.mUndeclaredUses ) {
                        visit( GetAccessHistory( handle ), exclusive );
                    }
                } };

                bool joins{ mBarrierGroupingEnabled && !mFineGrainedBarriers && isOpen };

                forEachUse( [&]( const FGBarrierHistory *history, const FGBarrierHistory &scope ) {
                    const auto used{ mBarrierGroupUses.find( history ) };

                    joins = joins && ( used == mBarrierGroupUses.end() || AreSharedReads( used->second, scope ) );
                } );

                if ( !joins ) {
                    mBarrierGroupUses.clear();
                    first = index;
                    isOpen = true;
                }

                // Two uses of one history by the same pass that cannot share stay exclusive.
                forEachUse( [&]( const FGBarrierHistory *history, const FGBarrierHistory &scope ) {
                    auto &used{ mBarrierGroupUses[history] };

                    used = used.mIsValid && !AreSharedReads( used, scope ) ? exclusive : scope;
                } );

                mBarrierGroups[index].mFirst = first;
                mBarrierGroups[first].mEnd = index + 1;
            }

            mBarrierGroupUses.clear();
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
    auto FrameGraph::PlanReadGroups() -> void {
        MKT_BEGIN_PROFILER();

        mOpenReadGroups.clear();

        for ( auto index{ core::as<core::u32>( mFramePassOrder.size() ) }; index-- > 0; ) {
            auto &pass{ *mFramePasses[index] };

            pass.mReadGroups.clear();

            if ( !IsPassExecutable( pass ) ) {
                continue;
            }

            const auto owner{ mSchedule.mBatchOfPass[index] };
            const bool mayGroup{ mReadBarrierMergingEnabled && !mFineGrainedBarriers && owner >= 0 &&
                                 mSchedule.mBatches[owner].mQueue == rhi::QueueType::eGraphics };

            // Only textures and buffers with storage take part; the key is the access history
            // their barriers read, which resources sharing storage share.
            const auto getHistory{ [&]( FGResourceHandle handle ) -> const FGBarrierHistory * {
                const auto &resource{ mResourceManager->Get( handle ) };
                const bool isGrouped{ ( resource.mType == FGResourceType::eTexture || resource.mType == FGResourceType::eBuffer ) && resource.mResource };

                return isGrouped ? &resource.GetBarrierHistory() : nullptr;
            } };

            // Writes first: they close the group of the later readers, also for this pass's own reads.
            eastl::fixed_vector<const FGBarrierHistory *, FrameGraphPass::kMaxResources> closed{};

            ForEachPassUse( pass, [&]( FGResourceHandle handle, const FGResourceTrack &usage ) {
                const auto *history{ getHistory( handle ) };

                if ( !history ) {
                    return;
                }

                const auto scope{ GetUseScope( mResourceManager->Get( handle ).mType, usage ) };

                if ( !mayGroup || ( scope.mAccess & rhi::BarrierAccessFlagsBits::Writes ) ) {
                    mOpenReadGroups.erase( history );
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

                auto scope{ GetUseScope( mResourceManager->Get( handle ).mType, usage ) };

                if ( const auto open{ mOpenReadGroups.find( history ) }; open != mOpenReadGroups.end() && open->second.mLayout == scope.mLayout ) {
                    scope.mStages |= open->second.mStages;
                    scope.mAccess |= open->second.mAccess;
                }

                mOpenReadGroups[history] = scope;
                pass.mReadGroups.emplace_back( handle, scope );
            } );
        }
    }

    auto FrameGraph::RecordBatches() -> void {
        MKT_BEGIN_PROFILER();

        mRecordedThisFrame = true;
        mWorkloadSwitchCount = 0;

        const auto graphicsCount{ mSchedule.mGraphicsBatchCount };

        // The graphics queue runs its batches back to back: the last kind of work carries over.
        FGWorkload previous{ FGWorkload::eNone };

        for ( core::u32 batchIndex{}; batchIndex < graphicsCount; ++batchIndex ) {
            auto &batch{ mSchedule.mBatches[batchIndex] };
            auto &commands{ *batch.mCommands };
            const bool isFirst{ batchIndex == 0 };
            const bool isLast{ batchIndex + 1 == graphicsCount };

            commands.Open( { .mScopeName = isFirst ? "TaskGraph Graphics Commands" : "TaskGraph Graphics Commands (split)" } );

            if ( isFirst ) {
#if defined( MIKOTO_ENABLE_TRACY )
                commands.CollectGpuProfile();
#endif
                if ( mGpuProfiler ) {
                    mGpuProfiler->BeginView( commands, mGpuView );
                }

                // Every access history restarts before anything records, on any queue.
                ResetTransientHistories();
            }

            BindResources( commands );

            // Batches ending here return their resources before any consumer records.
            for ( const auto wait: batch.mWaits ) {
                LeaveBatch( mSchedule.mBatches[wait], commands );

                for ( core::usize place{}; mObserver && place < mSchedule.mBatches[wait].mPasses.size(); ++place ) {
                    ShowWrites( *mFramePasses[mSchedule.mBatches[wait].mPasses[place]], commands );
                }
            }

            for ( auto index{ batch.mBegin }; index < batch.mEnd; ++index ) {
                if ( !IsPassExecutable( *mFramePasses[index] ) ) {
                    continue;
                }

                const auto owner{ mSchedule.mBatchOfPass[index] };
                const bool onGraphics{ owner == core::as<core::i32>( batchIndex ) };
                const auto workload{ RecordPass( index, mSchedule.mBatches[owner] ) };

                if ( mObserver && onGraphics ) {
                    ShowWrites( *mFramePasses[index], commands );
                }

                if ( onGraphics && workload != FGWorkload::eNone ) {
                    mWorkloadSwitchCount += previous != FGWorkload::eNone && workload != previous ? 1u : 0u;
                    previous = workload;
                }
            }

            // Batches starting here take their resources once their producers have recorded.
            for ( auto other{ graphicsCount }; other < mSchedule.mBatches.size(); ++other ) {
                auto &next{ mSchedule.mBatches[other] };

                if ( eastl::find( next.mWaits.begin(), next.mWaits.end(), batchIndex ) != next.mWaits.end() ) {
                    EnterBatch( next, commands );
                }
            }

            if ( isLast && mGpuProfiler ) {
                mGpuProfiler->EndView( commands );
            }

            commands.Close();
        }
    }

    auto FrameGraph::GetOutputSize( const FrameGraphPass &pass ) const -> core::uint2 {
        core::uint2 largest{};

        // A pass declares its output with the graph, or anew each frame.
        const auto consider{ [&]( const FGResourceHandle handle ) {
            const auto found{ mNodeControl->mResources.find( handle ) };
            const auto *texture{ found != mNodeControl->mResources.end() ? eastl::any_cast<FGTextureDescription>( &found->second.mDescription ) : nullptr };

            if ( texture && core::u64{ texture->mWidth } * texture->mHeight > core::u64{ largest.x } * largest.y ) {
                largest = { texture->mWidth, texture->mHeight };
            }
        } };

        for ( const auto handle: pass.mWriteResources ) {
            consider( handle );
        }

        for ( const auto &[handle, usage]: pass.mFrameResourceUsages ) {
            if ( usage.mAccess == FGResourceAccess::eWrite || usage.mAccess == FGResourceAccess::eWriteConcurrent ) {
                consider( handle );
            }
        }

        return largest;
    }

    auto FrameGraph::RecordPass( core::u32 index, const FGBatch &batch ) -> FGWorkload {
        auto &pass{ *mFramePasses[index] };
        rhi::CommandListHandle list{ batch.mCommands };
        auto &commands{ *list };

        pass.mCommandList = list;

        // Built per execution: the pass's contexts are views over it.
        FGPassRecording recording{ pass, *mNodeControl, *mResourceManager, mDevice, mPipelineLayout.GetPtr(), commands, mGpuProfiler };

#if defined( MIKOTO_ENABLE_TRACY )
        // Attribute CPU command recording to the pass declaration. GPU zones belong to
        // the first graphics batch's list, where the Tracy context collects them.
        // https://github.com/wolfpld/tracy/blob/v0.14.1/public/client/TracyScoped.hpp
        const bool tracyZone{ batch.mCommands.GetPtr() == mSchedule.mBatches.front().mCommands.GetPtr() };

        const eastl::string_view file{ pass.mSourceLocation.file_name() };
        const eastl::string_view function{ pass.mSourceLocation.function_name() };
        
        const tracy::ScopedZone cpuZone{ pass.mSourceLocation.line(), file.data(), file.size(), function.data(), function.size(), pass.mName.data(), pass.mName.size(), core::u32{}, MIKOTO_TRACY_CALLSTACK_DEPTH, true };
#endif

        const bool isLabeled{ mFlags.Has( FrameGraphFlagsBits::EnableDebugNames ) };

        if ( isLabeled ) {
            commands.BeginDebugLabel( pass.mDebugLabel, rhi::kColorTransparent );
        }

        // Resource transitions count towards the GPU cost of the pass.
#if defined( MIKOTO_ENABLE_TRACY )
        if ( tracyZone ) {
            commands.BeginGpuProfileZone( pass.mName, pass.mSourceLocation );
        }
#endif

        if ( mGpuProfiler && mGpuProfiler->IsMeasuringPasses() ) {
            mGpuProfiler->BeginScope( commands, pass.mName, pass.mGroup, GetOutputSize( pass ) );
        }

        // The pass's statistics include the barriers it records: those of its whole
        // barrier group when it is the first pass of one, none when it is a later one.
        const rhi::CommandListStatistics baseline{ commands.GetStatistics() };
        SubmitResourceBarriers( index, commands );

        core::Timer timer{ false };

        pass.mExecuteCallback( recording, mBlackboard );
        recording.RestoreTargets();

        const auto work{ commands.GetStatistics() - baseline };

        if ( mGpuProfiler ) {
            mGpuProfiler->EndScope( commands, work );
        }

#if defined( MIKOTO_ENABLE_TRACY )
        if ( tracyZone ) {
            commands.EndGpuProfileZone();
        }
#endif

        if ( mFlags.Has( FrameGraphFlagsBits::EnableStatistics ) ) {
            UpdateStatistics( pass, work, timer.GetCurrentProgress( core::TimeUnit::eMilliseconds ) );
        }

        pass.mHasRecorded = true;
        ++mExecutedPassCount;

        if ( isLabeled ) {
            commands.EndDebugLabel();
        }

        if ( pass.mExecutionPolicy == FGExecutionPolicy::eOnce || pass.mExecutionPolicy == FGExecutionPolicy::eOnWake ) {
            pass.mIsAlive = false;
        }

        // What the pass recorded decides its kind of work; a pass mixing draws and dispatches
        // counts as drawing.
        if ( work.mDrawCallCount + work.mIndirectDrawCallCount > 0 ) {
            return FGWorkload::eGraphics;
        }

        if ( work.mDispatchCallCount + work.mRayDispatchCallCount > 0 ) {
            return FGWorkload::eCompute;
        }

        return pass.mType == FGPassType::eTransfer ? FGWorkload::eCopy : FGWorkload::eNone;
    }

    auto FrameGraph::UpdateStatistics( const FrameGraphPass &pass, const rhi::CommandListStatistics &work, const core::f64 elapsed ) -> void {
        auto &statistics{ *mStatisticsManager->GetNode( pass.mName ) };

        statistics.mLastExecutionTime = elapsed;
        statistics.mCommands = work;
        statistics.mDrawCallCount = core::as<core::u32>( work.mDrawCallCount );
        statistics.mDispatchCallCount = core::as<core::u32>( work.mDispatchCallCount );

        if ( statistics.mExecutionCount == 0 || elapsed < statistics.mMinExecutionTime ) {
            statistics.mMinExecutionTime = elapsed;
        }

        if ( statistics.mExecutionCount == 0 || elapsed > statistics.mMaxExecutionTime ) {
            statistics.mMaxExecutionTime = elapsed;
        }

        ++statistics.mExecutionCount;
    }

    // Afterwards everything is as the pass left it, so that the plan of the frame still holds.
    auto FrameGraph::ShowWrites( const FrameGraphPass &pass, rhi::ICommandList &commands ) -> void {
        const auto readScope{ GetUseScope( FGResourceType::eTexture, { .mStages = { FGPipelineStage::eComputeShader }, .mAccess = FGResourceAccess::eRead } ) };

        ForEachPassUse( pass, [&]( const FGResourceHandle handle, const FGResourceTrack &usage ) {
            const auto view{ mNodeControl->mTextureStorage.find( handle ) };
            const auto storage{ view == mNodeControl->mTextureStorage.end() ? handle : view->second };

            if ( !IsWriteAccess( usage.mAccess ) || !mObserver->Wants( pass.mName, storage ) ) {
                return;
            }

            auto &resource{ mResourceManager->Get( storage ) };

            if ( resource.mType != FGResourceType::eTexture || !resource.mResource ) {
                return;
            }

            const rhi::TextureHandle texture{ core::checked_cast<rhi::ITexture *>( resource.mResource.GetPtr() ) };
            const auto leftIn{ GetCurrentScope( resource, commands ) };

            if ( !( texture->GetTextureUsage() & rhi::TextureUsageFlagsBits::ShaderResource ) || !HasTransferableContents( resource, leftIn ) ) {
                return;
            }

            const FGPassBarrier before{ MKT_ADDRESSOF( resource ), readScope };
            RecordPassBarriers( commands, { MKT_ADDRESSOF( before ), 1 }, false );
            mObserver->OnWritten( MKT_ADDRESSOF( commands ), pass.mName, storage, texture );
            const FGPassBarrier after{ MKT_ADDRESSOF( resource ), leftIn };
            RecordPassBarriers( commands, { MKT_ADDRESSOF( after ), 1 }, false );
        } );
    }

    auto FrameGraph::BindResources( rhi::ICommandList &commands ) -> void {
        MKT_BEGIN_PROFILER();

        // Fixed-slot passes bind their own tables at each draw or dispatch.
        if ( !mBindless ) {
            return;
        }

        // The descriptor table and layout are shared by every graph pipeline. Graphics
        // lists also execute compute passes, and the two bind points keep separate state.
        eastl::fixed_vector<rhi::PipelineType, 2> bindPoints{};

        switch ( commands.GetQueueType() ) {
            case rhi::QueueType::eGraphics:
                bindPoints.push_back( rhi::PipelineType::eGraphics );
                bindPoints.push_back( rhi::PipelineType::eCompute );
                break;
            case rhi::QueueType::eCompute:
                bindPoints.push_back( rhi::PipelineType::eCompute );
                break;
            default:
                // Decode and copy queues bind no pipelines.
                return;
        }

        auto table{ mDevice->GetDescriptorHeap()->GetTable() };

        for ( const auto bindPoint: bindPoints ) {
            commands.BindPipelineResources( rhi::BindResourcesDescription{}
                    .AddResourceSet( 0, table.GetPtr() )
                    .SetPipelineLayout( mPipelineLayout.GetPtr() )
                    .SetBindPoint( bindPoint ) );
        }
    }

    auto FrameGraph::GetFirstBatchUse( const FGBatch &batch, FGResourceHandle handle ) const -> FGBarrierHistory {
        const auto &resource{ mResourceManager->Get( handle ) };

        for ( const auto index: batch.mPasses ) {
            const auto &pass{ *mFramePasses[index] };

            // A frame declaration overrides the static one, as in SubmitResourceBarriers.
            if ( const auto usage{ pass.mFrameResourceUsages.find( handle ) }; usage != pass.mFrameResourceUsages.end() ) {
                return GetUseScope( resource.mType, usage->second );
            }

            if ( const auto usage{ pass.mResourceUsages.find( handle ) }; usage != pass.mResourceUsages.end() ) {
                return GetUseScope( resource.mType, usage->second );
            }
        }

        // Bound without a declaration: keep it generally accessible.
        return FGBarrierHistory{
            .mStages = rhi::PipelineStageFlagsBits::AllCommands,
            .mAccess = rhi::BarrierAccessFlagsBits::MemoryRead | rhi::BarrierAccessFlagsBits::MemoryWrite,
            .mLayout = resource.mType == FGResourceType::eTexture ? rhi::TextureLayoutBits::General : rhi::TextureLayoutBits::Unknown,
            .mIsValid = true,
        };
    }

    auto FrameGraph::EnterBatch( FGBatch &batch, rhi::ICommandList &graphics ) -> void {
        MKT_BEGIN_PROFILER();

        auto *graphicsQueue{ mDevice->GetQueue( rhi::QueueType::eGraphics ) };
        auto *queue{ mDevice->GetQueue( batch.mQueue ) };
        auto &commands{ *batch.mCommands };

        commands.Open( { .mScopeName = string::Format( "TaskGraph {} Commands", FGTaskRecorder::GetQueueName( batch.mQueue ) ) } );
        BindResources( commands );

        for ( const auto handle: batch.mResources ) {
            auto &resource{ mResourceManager->Get( handle ) };

            if ( !resource.mResource ) {
                continue;
            }

            const auto before{ GetCurrentScope( resource, graphics ) };

            // Nothing to keep: the batch's first barrier initializes or discards it.
            if ( !HasTransferableContents( resource, before ) ) {
                continue;
            }

            const auto after{ GetFirstBatchUse( batch, handle ) };
            HandOff( resource, before, after, graphics, graphicsQueue, commands, queue );
            resource.GetBarrierHistory() = after;
        }
    }

    auto FrameGraph::LeaveBatch( FGBatch &batch, rhi::ICommandList &graphics ) -> void {
        MKT_BEGIN_PROFILER();

        auto *graphicsQueue{ mDevice->GetQueue( rhi::QueueType::eGraphics ) };
        auto *queue{ mDevice->GetQueue( batch.mQueue ) };
        auto &commands{ *batch.mCommands };

        for ( const auto handle: batch.mResources ) {
            auto &resource{ mResourceManager->Get( handle ) };

            if ( !resource.mResource ) {
                continue;
            }

            // Includes what the queue's own commands refined, such as decode references.
            const auto before{ GetCurrentScope( resource, commands ) };

            if ( !HasTransferableContents( resource, before ) ) {
                continue;
            }

            // The layout is kept, except the encoder's, which means nothing to other queues. The
            // access is restated in generic terms graphics understands; graphics consumers
            // transition from here with their own barriers.
            const bool written{ static_cast<bool>( before.mAccess & rhi::BarrierAccessFlagsBits::Writes ) };
            const FGBarrierHistory after{
                .mStages = rhi::PipelineStageFlagsBits::AllCommands,
                .mAccess = written ? rhi::BarrierAccessFlagsBits::MemoryRead | rhi::BarrierAccessFlagsBits::MemoryWrite
                                   : rhi::BarrierAccessFlagsBits::MemoryRead,
                .mLayout = before.mLayout == rhi::TextureLayoutBits::VideoEncodeSource ? rhi::TextureLayoutBits::General : before.mLayout,
                .mIsValid = true,
            };

            HandOff( resource, before, after, commands, queue, graphics, graphicsQueue );
            resource.GetBarrierHistory() = after;
        }

        commands.Close();
    }

    auto FrameGraph::SubmitBatches() -> void {
        const core::u64 submissionFenceValue{ mFenceValue++ };

        RetireFrameImports();

        mRecorder->Submit( mSchedule, *mScheduler, mFence, submissionFenceValue );
        mScheduler->Execute();

        ProcessReadbackTasks( submissionFenceValue );
    }

    auto FrameGraph::SetAsyncComputeEnabled( bool enabled ) -> void {
        // Reordering keeps async-capable passes in place only while async compute runs.
        mFrameOrderDirty |= mPassReorderingEnabled && mAsyncComputeEnabled != enabled;
        mAsyncComputeEnabled = enabled;
    }

    auto FrameGraph::IsAsyncComputeActive() const -> bool {
        // A compute queue aliasing graphics cannot overlap anything.
        const auto *graphicsQueue{ mDevice->GetQueue( rhi::QueueType::eGraphics ) };
        const auto *computeQueue{ mDevice->GetQueue( rhi::QueueType::eCompute ) };

        return mAsyncComputeEnabled && !mIsMeasuredAlone && computeQueue && computeQueue != graphicsQueue;
    }

    auto FrameGraph::IsAsyncComputeEnabled() const -> bool {
        return mAsyncComputeEnabled;
    }

    auto FrameGraph::SetReadBarrierMergingEnabled( bool enabled ) -> void {
        mReadBarrierMergingEnabled = enabled;
    }

    auto FrameGraph::IsReadBarrierMergingEnabled() const -> bool {
        return mReadBarrierMergingEnabled;
    }

    auto FrameGraph::SetBarrierGroupingEnabled( bool enabled ) -> void {
        mBarrierGroupingEnabled = enabled;
    }

    auto FrameGraph::IsBarrierGroupingEnabled() const -> bool {
        return mBarrierGroupingEnabled;
    }

    auto FrameGraph::SetPassReorderingEnabled( bool enabled ) -> void {
        // The frame order is rebuilt by the next Execute().
        mFrameOrderDirty |= mPassReorderingEnabled != enabled;
        mPassReorderingEnabled = enabled;
    }

    auto FrameGraph::IsPassReorderingEnabled() const -> bool {
        return mPassReorderingEnabled;
    }

    auto FrameGraph::SetWorkloadBatchingEnabled( bool enabled ) -> void {
        // The frame order is rebuilt by the next Execute().
        mFrameOrderDirty |= mWorkloadBatchingEnabled != enabled;
        mWorkloadBatchingEnabled = enabled;
    }

    auto FrameGraph::IsWorkloadBatchingEnabled() const -> bool {
        return mWorkloadBatchingEnabled;
    }

    auto FrameGraph::SetFineGrainedBarriersEnabled( bool enabled ) -> void {
        mFineGrainedBarriers = enabled;
    }

    auto FrameGraph::IsFineGrainedBarriersEnabled() const -> bool {
        return mFineGrainedBarriers;
    }

    auto FrameGraph::GetAsyncComputePassCount() const -> core::u32 {
        return mSchedule.GetPassCount( rhi::QueueType::eCompute );
    }

    auto FrameGraph::GetAsyncComputeWindowCount() const -> core::u32 {
        return mSchedule.GetBatchCount( rhi::QueueType::eCompute );
    }

    auto FrameGraph::GetBatchCount() const -> core::u32 {
        return core::as<core::u32>( mSchedule.mBatches.size() );
    }
}// namespace mikoto::renderer
