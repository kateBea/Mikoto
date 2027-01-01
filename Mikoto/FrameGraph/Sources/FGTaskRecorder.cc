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
#include <EASTL/fixed_vector.h>
#include <EASTL/span.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Timer.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FGTaskRecorder.hh>
#include <FrameGraph/FrameGraph.hh>
#include <FrameGraph/GpuProfiler.hh>

#include <Logging/Assert.hh>

#include <Rhi/Buffer.hh>
#include <Rhi/Denoiser.hh>
#include <Rhi/Descriptor.hh>
#include <Rhi/Texture.hh>
#include <Rhi/Utility.hh>

namespace mikoto::graphics {

    // =================================================
    // Barriers
    // =================================================

    /** A resource and the scope its barrier must bring it to: the layout, stages and accesses of its next uses. */
    using FGPassBarrier = eastl::pair<FGResource *, FGBarrierHistory>;

    // After this, nothing that came before is still at work.
    static constexpr rhi::ResourceUsage kEverythingBefore{
        .mStages = rhi::PipelineStageFlagsBits::AllCommands,
        .mAccess = rhi::BarrierAccessFlagsBits::MemoryRead | rhi::BarrierAccessFlagsBits::MemoryWrite,
        .mLayout = rhi::TextureLayoutBits::Unknown,
    };

    /**
     * Tells whether a read-after-read barrier adds no dependency.
     * Graph history accumulates every reader scope since the last write. When a new
     * read uses the same layout and its stages and accesses are already part of
     * that accumulated scope, the earlier barrier already made the write visible to
     * it, so emitting another one only adds a pipeline stall.
     * https://docs.vulkan.org/guide/latest/synchronization_examples.html
     * @param type Only textures and buffers are eligible; denoisers keep global barriers.
     * @param beforeKnown False for first uses, which must always transition.
     * @param before Accumulated scope recorded for the resource.
     * @param after Scope required by the consuming pass.
     * @returns True when the barrier can be skipped without changing history.
     */
    MKT_NODISCARD static auto IsBarrierRedundant( FGResourceType type, bool beforeKnown,
        const rhi::ResourceUsage &before, const rhi::ResourceUsage &after, bool concurrentWrites ) -> bool {
        using BAccessFlags = rhi::BarrierAccessFlagsBits;
        using BStageFlags = rhi::PipelineStageFlagsBits;

        if ( type != FGResourceType::eTexture && type != FGResourceType::eBuffer ) {
            return false;
        }

        if ( !beforeKnown || before.mLayout != after.mLayout ) {
            return false;
        }

        // Within a run of concurrent writes, the barrier before the run already covers a writer
        // whose stages and accesses it named; the writers need no ordering among themselves.
        if ( !concurrentWrites && ( ( before.mAccess & BAccessFlags::Writes ) || ( after.mAccess & BAccessFlags::Writes ) ) ) {
            return false;
        }

        const bool stagesCovered{ !( after.mStages & ~before.mStages ) };
        const bool accessCovered{ !( after.mAccess & ~before.mAccess ) };

        // An empty "before" scope carries no availability from the writer.
        const bool beforeHasScope{ before.mStages != BStageFlags::None };

        return beforeHasScope && stagesCovered && accessCovered;
    }

    /**
     * Records the given transitions in one call. Each starts from the most recent scope
     * known for the resource (this list's own recorded use, else the graph's history)
     * and ends at the given scope. With @p skipCoveredReads, read-after-read barriers
     * already covered by the history are skipped. Histories advance only for recorded barriers.
     */
    static auto RecordPassBarriers( rhi::ICommandList &commands, eastl::span<const FGPassBarrier> barriers, bool skipCoveredReads ) -> void {
        MKT_BEGIN_PROFILER();

        if ( barriers.empty() ) {
            return;
        }

        struct PendingState {
            FGResource *mResource{};
            FGBarrierHistory mHistory{};
        };

        rhi::BarrierDescription description{};
        eastl::fixed_vector<PendingState, 20> pendingStates{};
        pendingStates.reserve( barriers.size() );

        for ( const auto &[entry, required]: barriers ) {
            FGResource &resource{ *entry };

            if ( resource.mType == FGResourceType::eAccelerationStructure ) {
                // Graph edges order build and trace passes. Native Build records the
                // AS-write to AS-read barrier, including BLAS-to-TLAS visibility.
                continue;
            }

            auto *deviceResource{ core::checked_cast<rhi::DeviceObject *>( resource.mResource.GetPtr() ) };
            const auto &history{ resource.GetBarrierHistory() };
            auto before{ history.mUsage };

            if ( !history.mIsValid && resource.mIsTransient ) {
                // Aliased memory: discard whatever the previous occupant left, after
                // all earlier work in the submission has finished with that memory.
                before = kEverythingBefore;
            }
            else if ( !history.mIsValid ) {
                // Creation metadata describes only first use. Imported producers
                // seed graph history explicitly; buffers require no image layout.
                const bool isTexture{ resource.mType == FGResourceType::eTexture };
                const auto layout{ isTexture ? core::checked_cast<rhi::ITexture *>( deviceResource )->GetInitialLayout() : before.mLayout };

                if ( !isTexture || layout != rhi::TextureLayoutBits::Unknown ) {
                    before = kEverythingBefore;
                }

                before.mLayout = layout;
            }

            // Queue acquisitions and earlier intra-pass copies are more recent
            // than persistent graph history (notably newly decoded video images).
            const auto recorded{ commands.GetResourceUsage( deviceResource ) };

            if ( recorded ) {
                before = *recorded;
            }

            // The scope may cover more than one use: the reads of a read group, and the
            // passes of a barrier group reading the same resource.
            const auto &after{ required.mUsage };
            const bool concurrentWrites{ history.mConcurrentWrite && required.mConcurrentWrite };

            if ( skipCoveredReads && IsBarrierRedundant( resource.mType, history.mIsValid || recorded.has_value(), before, after, concurrentWrites ) ) {
                // An earlier barrier already made the last write visible to these
                // stages and accesses, in this layout. Re-emitting it only stalls.
                continue;
            }

            switch ( resource.mType ) {
                case FGResourceType::eDenoiser: {
                    if ( !core::checked_cast<rhi::DenoiserBase *>( deviceResource )->IsReady() ) {
                        break;
                    }
                    // The SDK owns hidden weights/scratch/history allocations.
                    // Cover those allocations with graph-generated global visibility.
                    description.mMemory.push_back( rhi::MemoryBarrierDescription{
                        .mStageBefore = before.mStages,
                        .mAccessBefore = before.mAccess,
                        .mStageAfter = after.mStages,
                        .mAccessAfter = after.mAccess,
                    } );
                    break;
                }
                case FGResourceType::eTexture: {
                    description.AddTexture( rhi::GetTextureBarrier( core::checked_cast<rhi::ITexture *>( resource.mResource.GetPtr() ), before, after ) );
                    break;
                }

                case FGResourceType::eBuffer: {
                    description.AddBuffer( rhi::BufferBarrierDescription{}
                            .SetBuffer( core::checked_cast<rhi::IBuffer *>( resource.mResource.GetPtr() ) )
                            .SetBeforeStage( before.mStages )
                            .SetBeforeAccess( before.mAccess )
                            .SetAfterStage( after.mStages )
                            .SetAfterAccess( after.mAccess ) );
                    break;
                }

                default:
                    MKT_ASSERT( false, "Unknown resource type" );
                    continue;
            }

            // Keep all outstanding reader scopes until a write or layout change.
            // A barrier is still emitted between reads: it carries availability
            // from the preceding writer to consumers at a different shader stage.
            const auto nextHistory{ history.Next( after, required.mConcurrentWrite ) };
            pendingStates.push_back( PendingState{ .mResource = &resource, .mHistory = nextHistory } );
        }

        commands.SetBarrier( description );

        // Publish only after recording. Compilation and skipped passes must not
        // advance either the layout or its access history.
        for ( auto &pending: pendingStates ) {
            pending.mResource->GetBarrierHistory() = pending.mHistory;
        }
    }

    // =================================================
    // Recording
    // =================================================

    static auto GetQueueName( const rhi::QueueType queue ) -> core::cstr {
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

    // Records one release/acquire pair; the batch timelines order the two queues.
    static auto HandOff( FGResource &resource, const FGBarrierHistory &before, const FGBarrierHistory &after,
        rhi::ICommandList &source, rhi::IQueue *sourceQueue,
        rhi::ICommandList &destination, rhi::IQueue *destinationQueue ) -> void {
        if ( resource.mType == FGResourceType::eTexture ) {
            const auto barrier{ rhi::GetTextureBarrier( core::checked_cast<rhi::ITexture *>( resource.mResource.GetPtr() ), before.mUsage, after.mUsage ) };

            source.ReleaseResource( barrier, destinationQueue );
            destination.AcquireResource( barrier, sourceQueue );
            return;
        }

        const auto barrier{ rhi::BufferBarrierDescription{}
            .SetBuffer( core::checked_cast<rhi::IBuffer *>( resource.mResource.GetPtr() ) )
            .SetBeforeStage( before.mUsage.mStages )
            .SetBeforeAccess( before.mUsage.mAccess )
            .SetAfterStage( after.mUsage.mStages )
            .SetAfterAccess( after.mUsage.mAccess ) };

        source.ReleaseResource( barrier, destinationQueue );
        destination.AcquireResource( barrier, sourceQueue );
    }

    // The most recent scope: this recording's barriers, else graph history.
    static auto GetCurrentScope( FGResource &resource, const rhi::ICommandList &commands ) -> FGBarrierHistory {
        auto scope{ resource.GetBarrierHistory() };
        const auto *object{ core::checked_cast<rhi::DeviceObject *>( resource.mResource.GetPtr() ) };

        if ( const auto recorded{ commands.GetResourceUsage( object ) } ) {
            scope = FGBarrierHistory{
                .mUsage = *recorded,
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

        return resource.mType != FGResourceType::eTexture || scope.mUsage.mLayout != rhi::TextureLayoutBits::Unknown;
    }

    FGTaskRecorder::FGTaskRecorder( rhi::IGpuDevice *device, const FrameGraphFlags flags, FGSubmitCallback submit )
        : mDevice{ device },
          mFlags{ flags },
          mSubmit{ eastl::move( submit ) } {
        if ( !mDevice || !mSubmit ) {
            MKT_THROW_INVALID_ARGUMENT( "Recording a frame graph needs a GPU Device and somebody who submits." );
        }

        // Command lists and queue timelines are created when a batch first needs them.
        mFrameFence = mDevice->CreateFence( mFrameValue );
    }

    auto FGTaskRecorder::GetCompletedFrame() const -> core::u64 {
        return mFrameFence->GetCompletionValue();
    }

    auto FGTaskRecorder::GetStatistics() const -> FGRecordingStatistics {
        return mStatistics;
    }

    auto FGTaskRecorder::AssignCommands( const FGSchedule &schedule ) -> void {
        mBatches.clear();
        mBatches.resize( schedule.mBatches.size() );

        for ( auto &queue: mQueues ) {
            queue.mAcquired = 0;
        }

        for ( core::u32 index{}; index < schedule.mBatches.size(); ++index ) {
            const auto queue{ schedule.mBatches[index].mQueue };
            mBatches[index].mCommands = GetCommands( queue, GetQueue( queue ).mAcquired++ );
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
            if ( waited[index] ) {
                mBatches[index].mSignal = ++GetQueue( schedule.mBatches[index].mQueue ).mValue;
            }
        }
    }

    auto FGTaskRecorder::Record( const FGFramePlan &plan, const FGFrameContext &frame ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &schedule{ plan.mSchedule };
        const auto graphicsCount{ schedule.mGraphicsBatchCount };

        mStatistics = {};
        AssignCommands( schedule );

        // Every access history of theirs restarts before anything records, on any queue.
        frame.mResources.ResetTransientHistories();

        // The graphics queue runs its batches back to back: the last kind of work carries over.
        FGWorkload previous{ FGWorkload::eNone };

        for ( core::u32 batchIndex{}; batchIndex < graphicsCount; ++batchIndex ) {
            const auto &batch{ schedule.mBatches[batchIndex] };
            auto commandList{ mBatches[batchIndex].mCommands };
            auto &commands{ *commandList };
            const bool isFirst{ batchIndex == 0 };
            const bool isLast{ batchIndex + 1 == graphicsCount };

            commands.Open( { .mScopeName = isFirst ? "TaskGraph Graphics Commands" : "TaskGraph Graphics Commands (split)" } );

            if ( isFirst ) {
#if defined( MIKOTO_ENABLE_TRACY )
                commands.CollectGpuProfile();
#endif
                if ( frame.mProfiler ) {
                    frame.mProfiler->BeginView( commands, frame.mGpuView );
                }
            }

            BindResources( frame, commands );

            // Batches ending here return their resources before any consumer records.
            for ( const auto wait: batch.mWaits ) {
                LeaveBatch( plan, frame, wait, commands );

                for ( const auto index: schedule.mBatches[wait].mPasses ) {
                    ShowWrites( *plan.mPasses[index], frame, commands );
                }
            }

            for ( auto index{ batch.mBegin }; index < batch.mEnd; ++index ) {
                if ( !IsPassExecutable( *plan.mPasses[index] ) ) {
                    continue;
                }

                const bool onGraphics{ schedule.mBatchOfPass[index] == core::as<core::i32>( batchIndex ) };
                const auto workload{ RecordPass( plan, frame, index ) };

                if ( onGraphics ) {
                    ShowWrites( *plan.mPasses[index], frame, commands );
                }

                if ( onGraphics && workload != FGWorkload::eNone ) {
                    mStatistics.mWorkloadSwitchCount += previous != FGWorkload::eNone && workload != previous ? 1u : 0u;
                    previous = workload;
                }
            }

            // Batches starting here take their resources once their producers have recorded.
            for ( const auto other: batch.mStarts ) {
                EnterBatch( plan, frame, other, commands );
            }

            if ( isLast && frame.mProfiler ) {
                frame.mProfiler->EndView( commands );
            }

            commands.Close();
        }

        for ( const auto &batch: mBatches ) {
            mStatistics.mCommands += batch.mCommands->GetStatistics();
        }
    }

    static auto UpdateStatistics( FGPassStatistics &statistics, const rhi::CommandListStatistics &work, const core::f64 elapsed ) -> void {
        const bool isFirst{ statistics.mExecutionCount == 0 };

        statistics.mCommands = work;
        statistics.mLastExecutionTime = elapsed;
        statistics.mMinExecutionTime = isFirst ? elapsed : eastl::min( statistics.mMinExecutionTime, elapsed );
        statistics.mMaxExecutionTime = isFirst ? elapsed : eastl::max( statistics.mMaxExecutionTime, elapsed );

        ++statistics.mExecutionCount;
    }

    auto FGTaskRecorder::RecordPass( const FGFramePlan &plan, const FGFrameContext &frame, const core::u32 index ) -> FGWorkload {
        auto &pass{ *plan.mPasses[index] };
        rhi::CommandListHandle list{ mBatches[plan.mSchedule.mBatchOfPass[index]].mCommands };
        auto &commands{ *list };

        pass.mCommandList = list;

        // Built per execution: the pass's contexts are views over it.
        FGPassRecording recording{ pass, commands, frame };

#if defined( MIKOTO_ENABLE_TRACY )
        // Attribute CPU command recording to the pass declaration. GPU zones belong to
        // the first graphics batch's list, where the Tracy context collects them.
        // https://github.com/wolfpld/tracy/blob/v0.14.1/public/client/TracyScoped.hpp
        const bool tracyZone{ list.GetPtr() == mBatches.front().mCommands.GetPtr() };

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

        if ( frame.mProfiler && frame.mProfiler->IsMeasuringPasses() ) {
            frame.mProfiler->BeginScope( commands, pass.mName, pass.mGroup, GetPassOutputSize( pass, frame.mResources ) );
        }

        // The pass's statistics include the barriers it records: those of its whole
        // barrier group when it is the first pass of one, none when it is a later one.
        const rhi::CommandListStatistics baseline{ commands.GetStatistics() };
        RecordBarriers( plan, frame, index, commands );

        core::Timer timer{ false };

        pass.mExecuteCallback( recording, frame.mBlackboard );
        recording.RestoreTargets();

        const auto work{ commands.GetStatistics() - baseline };

        if ( frame.mProfiler ) {
            frame.mProfiler->EndScope( commands, work );
        }

#if defined( MIKOTO_ENABLE_TRACY )
        if ( tracyZone ) {
            commands.EndGpuProfileZone();
        }
#endif

        if ( mFlags.Has( FrameGraphFlagsBits::EnableStatistics ) ) {
            UpdateStatistics( pass.mStatistics, work, timer.GetCurrentProgress( core::TimeUnit::eMilliseconds ) );
        }

        pass.mHasRecorded = true;
        ++mStatistics.mPassCount;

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

    auto FGTaskRecorder::RecordBarriers( const FGFramePlan &plan, const FGFrameContext &frame, const core::u32 index, rhi::ICommandList &commands ) -> void {
        const auto group{ plan.mBarrierGroups[index] };

        // The first pass of a barrier group records the barriers of every member in one call.
        if ( group.mFirst != index ) {
            return;
        }

        eastl::vector<FGPassBarrier> barriers{};

        for ( auto member{ index }; member < group.mEnd; ++member ) {
            // Passes of other queues and passes that do not execute sit between the members.
            if ( plan.mBarrierGroups[member].mFirst != index ) {
                continue;
            }

            const auto &pass{ *plan.mPasses[member] };

            ForEachPassUse( pass, [&]( FGResourceHandle handle, const FGResourceTrack &usage ) {
                auto &resource{ frame.mResources.Get( handle ) };

                // Inactive optional imports have no native allocation to transition.
                if ( resource.mIsDeferredImport && !resource.mResource ) {
                    return;
                }

                // A read group already holds the scope of this read and of the reads after it.
                const auto grouped{ eastl::find_if( pass.mReadGroups.begin(), pass.mReadGroups.end(),
                    [handle]( const auto &read ) {
                        return read.first == handle;
                    } ) };
                const auto scope{ grouped != pass.mReadGroups.end() ? grouped->second : GetUseScope( resource.mType, usage ) };

                // Members reading the same resource share one barrier.
                const auto shared{ eastl::find_if( barriers.begin(), barriers.end(),
                    [&]( const FGPassBarrier &barrier ) {
                        return &barrier.first->GetBarrierHistory() == &resource.GetBarrierHistory() && AreSharedReads( barrier.second, scope );
                    } ) };

                if ( shared != barriers.end() ) {
                    shared->second.mUsage.mStages |= scope.mUsage.mStages;
                    shared->second.mUsage.mAccess |= scope.mUsage.mAccess;
                    return;
                }

                barriers.emplace_back( &resource, scope );
            } );
        }

        RecordPassBarriers( commands, barriers, frame.mOptimizations.Has( FGOptimizationBits::SkipCoveredBarriers ) );
    }

    // Afterwards everything is as the pass left it, so that the plan of the frame still holds.
    auto FGTaskRecorder::ShowWrites( const FGPass &pass, const FGFrameContext &frame, rhi::ICommandList &commands ) -> void {
        if ( !frame.mObserver ) {
            return;
        }

        const auto readScope{ GetUseScope( FGResourceType::eTexture, { .mStages = { FGPipelineStage::eComputeShader }, .mAccess = FGResourceAccess::eRead } ) };

        ForEachPassUse( pass, [&]( const FGResourceHandle handle, const FGResourceTrack &usage ) {
            const auto storage{ frame.mResources.GetStorage( handle ) };

            if ( !IsWriteAccess( usage.mAccess ) || !frame.mObserver->Wants( pass.mName, storage ) ) {
                return;
            }

            auto &resource{ frame.mResources.Get( storage ) };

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
            frame.mObserver->OnWritten( MKT_ADDRESSOF( commands ), pass.mName, storage, texture );
            const FGPassBarrier after{ MKT_ADDRESSOF( resource ), leftIn };
            RecordPassBarriers( commands, { MKT_ADDRESSOF( after ), 1 }, false );
        } );
    }

    auto FGTaskRecorder::BindResources( const FGFrameContext &frame, rhi::ICommandList &commands ) -> void {
        MKT_BEGIN_PROFILER();

        // Fixed-slot passes bind their own tables at each draw or dispatch.
        if ( !frame.mLayout ) {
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
                    .SetPipelineLayout( frame.mLayout )
                    .SetBindPoint( bindPoint ) );
        }
    }

    static auto GetFirstBatchUse( const FGFramePlan &plan, const FGBatch &batch, const FGResource &resource ) -> FGBarrierHistory {
        const auto handle{ resource.mResourceID };

        for ( const auto index: batch.mPasses ) {
            const auto &pass{ *plan.mPasses[index] };

            // A frame declaration overrides the static one, as in RecordBarriers.
            if ( const auto usage{ pass.mFrameUses.find( handle ) }; usage != pass.mFrameUses.end() ) {
                return GetUseScope( resource.mType, usage->second );
            }

            if ( const auto usage{ pass.mUses.find( handle ) }; usage != pass.mUses.end() ) {
                return GetUseScope( resource.mType, usage->second );
            }
        }

        // Bound without a declaration: keep it generally accessible.
        return FGBarrierHistory{
            .mUsage = {
                .mStages = rhi::PipelineStageFlagsBits::AllCommands,
                .mAccess = rhi::BarrierAccessFlagsBits::MemoryRead | rhi::BarrierAccessFlagsBits::MemoryWrite,
                .mLayout = resource.mType == FGResourceType::eTexture ? rhi::TextureLayoutBits::General : rhi::TextureLayoutBits::Unknown,
            },
            .mIsValid = true,
        };
    }

    auto FGTaskRecorder::EnterBatch( const FGFramePlan &plan, const FGFrameContext &frame, const core::u32 index, rhi::ICommandList &graphics ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &batch{ plan.mSchedule.mBatches[index] };
        auto *graphicsQueue{ mDevice->GetQueue( rhi::QueueType::eGraphics ) };
        auto *queue{ mDevice->GetQueue( batch.mQueue ) };
        auto commandList{ mBatches[index].mCommands };
        auto &commands{ *commandList };

        commands.Open( { .mScopeName = string::Format( "TaskGraph {} Commands", GetQueueName( batch.mQueue ) ) } );
        BindResources( frame, commands );

        for ( const auto handle: batch.mResources ) {
            auto &resource{ frame.mResources.Get( handle ) };

            if ( !resource.mResource ) {
                continue;
            }

            const auto before{ GetCurrentScope( resource, graphics ) };

            // Nothing to keep: the batch's first barrier initializes or discards it.
            if ( !HasTransferableContents( resource, before ) ) {
                continue;
            }

            const auto after{ GetFirstBatchUse( plan, batch, resource ) };
            HandOff( resource, before, after, graphics, graphicsQueue, commands, queue );
            resource.GetBarrierHistory() = after;
        }
    }

    auto FGTaskRecorder::LeaveBatch( const FGFramePlan &plan, const FGFrameContext &frame, const core::u32 index, rhi::ICommandList &graphics ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &batch{ plan.mSchedule.mBatches[index] };
        auto *graphicsQueue{ mDevice->GetQueue( rhi::QueueType::eGraphics ) };
        auto *queue{ mDevice->GetQueue( batch.mQueue ) };
        auto commandList{ mBatches[index].mCommands };
        auto &commands{ *commandList };

        for ( const auto handle: batch.mResources ) {
            auto &resource{ frame.mResources.Get( handle ) };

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
            const bool written{ static_cast<bool>( before.mUsage.mAccess & rhi::BarrierAccessFlagsBits::Writes ) };
            const FGBarrierHistory after{
                .mUsage = {
                    .mStages = rhi::PipelineStageFlagsBits::AllCommands,
                    .mAccess = written ? rhi::BarrierAccessFlagsBits::MemoryRead | rhi::BarrierAccessFlagsBits::MemoryWrite
                                       : rhi::BarrierAccessFlagsBits::MemoryRead,
                    .mLayout = before.mUsage.mLayout == rhi::TextureLayoutBits::VideoEncodeSource ? rhi::TextureLayoutBits::General : before.mUsage.mLayout,
                },
                .mIsValid = true,
            };

            HandOff( resource, before, after, commands, queue, graphics, graphicsQueue );
            resource.GetBarrierHistory() = after;
        }

        commands.Close();
    }

    auto FGTaskRecorder::Submit( const FGFramePlan &plan ) -> core::u64 {
        MKT_BEGIN_PROFILER();

        const auto &schedule{ plan.mSchedule };
        ++mFrameValue;

        // A batch on another queue starts after one graphics batch and ends before a later one. So each signal is
        // submitted before its waits, and each queue keeps its order.
        for ( core::u32 graphics{}; graphics < schedule.mGraphicsBatchCount; ++graphics ) {
            SubmitBatch( plan, graphics );

            for ( const auto other: schedule.mBatches[graphics].mStarts ) {
                SubmitBatch( plan, other );
            }
        }

        return mFrameValue;
    }

    auto FGTaskRecorder::SubmitBatch( const FGFramePlan &plan, const core::u32 index ) -> void {
        const auto &schedule{ plan.mSchedule };
        const auto &batch{ schedule.mBatches[index] };

        auto info{ rhi::SubmitInfo{}
            .AddCommandList( mBatches[index].mCommands ) };

        for ( const auto wait: batch.mWaits ) {
            info.AddWait( GetTimeline( schedule.mBatches[wait].mQueue ), mBatches[wait].mSignal );
        }

        if ( mBatches[index].mSignal != 0 ) {
            info.AddSignal( GetTimeline( batch.mQueue ), mBatches[index].mSignal );
        }

        // Every other batch returns before the last graphics batch, so this covers the frame.
        if ( index + 1 == schedule.mGraphicsBatchCount ) {
            info.AddSignal( mFrameFence, mFrameValue );
        }

        mSubmit( eastl::move( info ), batch.mQueue );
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

}// namespace mikoto::graphics
