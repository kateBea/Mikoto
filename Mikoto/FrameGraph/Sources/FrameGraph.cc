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
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Assets/ImageProcessing.hh>
#include <Assets/Utility.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Timer.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>
#include <FrameGraph/ShaderLibrary.hh>

#include <Logging/Logger.hh>

#include <Rhi/Buffer.hh>
#include <Rhi/Descriptor.hh>
#include <Rhi/Texture.hh>

namespace mikoto::graphics {

    // =================================================
    // Readbacks
    // =================================================

    auto FGReadbacks::Add( FGReadbackCallback callback, const bool runsEveryFrame ) -> void {
        mReadbacks.push_back( Readback{
            .mCallback = eastl::move( callback ),
            .mRunsEveryFrame = runsEveryFrame,
        } );
    }

    auto FGReadbacks::WaitFor( const core::u64 frame ) -> void {
        for ( auto &readback: mReadbacks ) {
            if ( readback.mFrame == 0 ) {
                readback.mFrame = frame;
            }
        }
    }

    auto FGReadbacks::Run( const core::u64 completedFrame, core::Blackboard &blackboard, const FGResources &resources ) -> void {
        MKT_BEGIN_PROFILER();

        // A callback may add others, which moves this list in memory.
        for ( core::usize index{}; index < mReadbacks.size(); ++index ) {
            if ( mReadbacks[index].mFrame == 0 || completedFrame < mReadbacks[index].mFrame ) {
                continue;
            }

            auto callback{ eastl::move( mReadbacks[index].mCallback ) };
            callback( blackboard, resources );

            if ( mReadbacks[index].mRunsEveryFrame ) {
                mReadbacks[index].mCallback = eastl::move( callback );
                mReadbacks[index].mFrame = 0;
            }
        }

        eastl::erase_if( mReadbacks, []( const Readback &readback ) {
            return !readback.mCallback;
        } );
    }

    // =================================================
    // Building: what there is
    // =================================================

    FrameGraph::FrameGraph( const FrameGraphCreateInfo &info )
        : mDevice{ info.mDevice },
          mShaderLibrary{ info.mShaderLibrary },
          mGraphs{ info.mGraphs },
          mFlags{ info.mFlags },
          mResources{ info.mDevice },
          mCompiler{ info.mDevice, info.mShaderLibrary, info.mFlags },
          mRecorder{ info.mDevice, info.mFlags, info.mSubmit } {
        if ( mGraphs ) {
            mGraphs->Add( *this );
        }
    }

    FrameGraph::~FrameGraph() {
        if ( mGraphs ) {
            mGraphs->Remove( *this );
        }
    }

    auto FrameGraph::Create( const FGBufferDescription &description ) -> FGBufferHandle {
        MKT_BEGIN_PROFILER();

        auto buffer{ rhi::BufferCreateDescription{}
            .SetBufferUsage( description.mBufferUsageFlags )
            .SetFormat( description.mFormat )
            .SetName( description.mName )
            .ForElement( description.mElementSizeBytes, description.mElementCount )
            .SetHeapType( description.mHeapType )
            .SetCpuAccessType( description.mHeapType == rhi::HeapType::eUpload ? rhi::AccessType::eWrite : rhi::AccessType::eRead )
            .SetByteSize( description.mElementSizeBytes ) };

        if ( description.mInitialContents ) {
            buffer.SetBufferUsage( rhi::BufferUsageFlagsBits::CopyDest )
                .SetByteSize( description.mInitialContents->GetSize() );
        }

        auto &resource{ mResources.Add( FGResourceType::eBuffer, description.mName, buffer ) };
        resource.mContents = description.mInitialContents;

        return { resource.mResourceID };
    }

    static auto WithUsage( FGTextureDescription description ) -> FGTextureDescription {
        if ( description.mUsage == rhi::TextureUsageFlagsBits::None ) {
            description.SetUsage( rhi::TextureUsageFlagsBits::ShaderResource );
        }

        return description;
    }

    auto FrameGraph::Create( const FGTextureDescription &description ) -> FGTextureHandle {
        MKT_BEGIN_PROFILER();
        return { mResources.Add( FGResourceType::eTexture, description.mName, WithUsage( description ) ).mResourceID };
    }

    auto FrameGraph::Create( const FGTextureDescription &description, const bool isKept ) -> FGTextureHandle {
        return isKept ? Create( description ) : CreateTransient( description );
    }

    auto FrameGraph::CreateTransient( const FGTextureDescription &description ) -> FGTextureHandle {
        MKT_BEGIN_PROFILER();
        return { mResources.AddTransient( WithUsage( description ) ).mResourceID };
    }

    auto FrameGraph::Create( const FGSamplerDescription &description ) -> FGSamplerHandle {
        MKT_BEGIN_PROFILER();
        return { mResources.Add( FGResourceType::eSampler, description.mName, description ).mResourceID };
    }

    auto FrameGraph::Create( const FGPipelineDescription &description ) -> FGPipelineHandle {
        MKT_BEGIN_PROFILER();
        return { mResources.Add( FGResourceType::ePipeline, description.mName, description ).mResourceID };
    }

    auto FrameGraph::CreateCompute( const eastl::string_view name, const filesystem::Path &shader ) -> FGPipelineHandle {
        return Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    auto FrameGraph::Create( const FGDenoiserDescription &description ) -> FGDenoiserHandle {
        return { mResources.Add( FGResourceType::eDenoiser, description.mName, static_cast<const rhi::DenoiserDescription &>( description ) ).mResourceID };
    }

    auto FrameGraph::Create( const FGAccelerationStructureDescription &description ) -> FGAccelerationStructureHandle {
        MKT_BEGIN_PROFILER();
        return { mResources.Add( FGResourceType::eAccelerationStructure, description.mName, description ).mResourceID };
    }

    auto FrameGraph::CreateShaderTable( const FGPipelineHandle pipeline ) -> FGShaderTableHandle {
        MKT_BEGIN_PROFILER();

        const auto name{ string::Format( "{} Shader Table", mResources.Get( pipeline.mHandle ).mName ) };
        return { mResources.Add( FGResourceType::eShaderTable, name, FGShaderTableDescription{ name, pipeline } ).mResourceID };
    }

    auto FrameGraph::LoadTexture( const filesystem::Path &path ) -> FGTextureHandle {
        MKT_BEGIN_PROFILER();

        const asset::ImageHandle image{ asset::ProcessImage2D( path ) };
        const auto texture{ asset::DescribeTexture( *image )
            .SetName( path.GetPath() )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource ) };

        auto &resource{ mResources.Add( FGResourceType::eTexture, path.GetPath(), texture ) };
        resource.mContents = image->mBufferSpan;
        resource.mSourcePath = path;

        return { resource.mResourceID };
    }

    auto FrameGraph::ImportBuffer( const rhi::BufferHandle &buffer ) -> FGBufferHandle {
        MKT_BEGIN_PROFILER();
        return buffer ? FGBufferHandle{ mResources.Import( FGResourceType::eBuffer, buffer, buffer->GetDebugName() ).mResourceID } : FGBufferHandle{};
    }

    auto FrameGraph::ImportTexture( const rhi::TextureHandle &texture, const rhi::ResourceUsage &initialUsage ) -> FGTextureHandle {
        MKT_BEGIN_PROFILER();

        if ( !texture ) {
            return {};
        }

        auto &resource{ mResources.Import( FGResourceType::eTexture, texture, texture->GetDebugName() ) };
        resource.SetFirstUsage( initialUsage );

        return { resource.mResourceID };
    }

    auto FrameGraph::ImportBuffer( const eastl::string_view name, FGBufferImportSource source ) -> FGBufferHandle {
        return mResources.ImportBuffer( name, eastl::move( source ) );
    }

    auto FrameGraph::ImportAccelerationStructure( const eastl::string_view name, FGAccelerationImportSource source ) -> FGAccelerationStructureHandle {
        return mResources.ImportAccelerationStructure( name, eastl::move( source ) );
    }

    auto FrameGraph::ImportTextures( const eastl::string_view name, FGTextureListSource source ) -> FGTextureListHandle {
        return mResources.ImportTextures( name, eastl::move( source ) );
    }

    auto FrameGraph::ImportBuffers( const eastl::string_view name, FGBufferListSource source ) -> FGBufferListHandle {
        return mResources.ImportBuffers( name, eastl::move( source ) );
    }

    // =================================================
    // Building: what happens
    // =================================================

    auto FrameGraph::AddTask( const FGTask &task, const std::source_location source ) -> void {
        MKT_BEGIN_PROFILER();

        if ( task.GetName().empty() || !task.GetCallback() ) {
            MKT_THROW_INVALID_ARGUMENT( "A graph task needs a name and an Executes callback." );
        }

        FGPass pass{
            .mName = eastl::string{ task.GetName() },
            .mGroup = eastl::string{ task.GetGroup() },
            .mDebugLabel = string::Format( "Pass: {}", task.GetName() ),
            .mSourceLocation = source,
            .mType = task.GetPassType(),
            .mKeepAlive = task.IsKeptAlive(),
            .mRunsWhen = task.GetWorkCondition(),
            .mExecutionPolicy = task.GetExecutionPolicy(),
            .mQueue = GetDefaultQueue( task.GetPassType() ),
            .mExecuteCallback = task.GetCallback(),
        };

        for ( const auto &use: task.GetUses() ) {
            if ( use.mIsList ) {
                pass.mListUses.push_back( FGListUse{ .mList = use.mHandle, .mType = use.mType, .mStage = use.mStage, .mAccess = use.mAccess } );
                continue;
            }

            if ( !mResources.Contains( use.mHandle ) ) {
                MKT_THROW_INVALID_ARGUMENT( string::Format( "Frame graph pass '{}' uses a resource that the graph doesn't have ( handle {} ).", pass.mName.c_str(), use.mHandle ) );
            }

            AddPassUse( pass, pass.mUses, mResources.Get( mResources.GetStorage( use.mHandle ) ), use.mStage, use.mAccess );
            AddDeclaredTextureUsage( use );

            if ( use.mSwitches ) {
                for ( const auto stage: { FGPipelineStage::ePixelShader, FGPipelineStage::eCopy } ) {
                    AddDeclaredTextureUsage( FGTaskUse{ .mHandle = use.mHandle, .mType = use.mType, .mStage = stage, .mAccess = FGResourceAccess::eRead } );
                }

                pass.mSwitchableTargets.push_back( use.mHandle );
            }
        }

        mPasses.Add( eastl::move( pass ) );
        mNeedsPlan = true;
    }

    auto FrameGraph::AddDeclaredTextureUsage( const FGTaskUse &use ) -> void {
        if ( auto *texture{ std::get_if<rhi::TextureCreateDescription>( MKT_ADDRESSOF( mResources.Get( use.mHandle ).mDescription ) ) } ) {
            texture->mUsage |= GetTextureUsage( use.mStage, use.mAccess );
        }
    }

    auto FrameGraph::AddRead( const eastl::string_view name, const FGPipelineStage stage, const FGTextureListHandle textures ) -> void {
        auto *pass{ mPasses.Find( name ) };

        if ( !pass ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "There is no frame graph pass '{}' to add a use to.", name ) );
        }

        pass->mListUses.push_back( FGListUse{
            .mList = textures.mHandle,
            .mStage = stage,
            .mAccess = FGResourceAccess::eRead,
        } );
    }

    auto FrameGraph::RegisterReadback( FGReadbackCallback callback, const bool runsEveryFrame ) -> void {
        mReadbacks.Add( eastl::move( callback ), runsEveryFrame );
    }

    auto FrameGraph::SwapTexturesAfterPass( const eastl::string_view pass, const FGTextureHandle first, const FGTextureHandle second ) -> void {
        if ( first.mHandle == second.mHandle || mResources.Get( first.mHandle ).mIsTransient || mResources.Get( second.mHandle ).mIsTransient ) {
            MKT_THROW_INVALID_ARGUMENT( "History swaps need two distinct persistent textures." );
        }

        mTextureSwaps.push_back( TextureSwap{
            .mPass = eastl::string{ pass },
            .mFirst = first,
            .mSecond = second,
        } );
    }

    auto FrameGraph::MarkOutput( const FGTextureHandle texture ) -> void {
        if ( texture.mHandle != 0 ) {
            mResources.Get( mResources.GetStorage( texture.mHandle ) ).mIsOutput = true;
            mNeedsPlan = true;
        }
    }

    auto FrameGraph::MarkOutput( const FGBufferHandle buffer ) -> void {
        if ( buffer.mHandle != 0 ) {
            mResources.Get( buffer.mHandle ).mIsOutput = true;
            mNeedsPlan = true;
        }
    }

    auto FrameGraph::Compile() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mCompiledFor = GetFrameOptimizations();
        mExecutionPlan = mCompiler.Compile( mPasses, mResources, mCompiledFor );
        mNeedsPlan = false;
    }

    // =================================================
    // Each frame
    // =================================================

    auto FrameGraph::PrepareResources( const FGResourcePreparationCallback &prepare ) -> void {
        if ( mExecutionPlan.mVersion == 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Frame graph must be compiled before resource preparation." );
        }

        mResources.ResolveImports();
        FGResourcePreparationContext context{ mResources };
        prepare( context, mBlackboard );
    }

    auto FrameGraph::Execute( const core::u64 frame ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( mExecutionPlan.mVersion == 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Frame graph must be compiled before execution." );
        }

        core::Timer timer{ false };
        auto lap{ [&timer, elapsed = core::f64{}]() mutable {
            const auto now{ timer.GetCurrentProgress( core::TimeUnit::eMilliseconds ) };
            const auto milliseconds{ now - elapsed };
            elapsed = now;
            return milliseconds;
        } };

        mLastFrame = frame;

        // Once for the whole frame: nothing below looks up who owns what anew.
        mResources.ResolveImports();

        const auto optimizations{ GetFrameOptimizations() };
        const bool hasOtherUses{ RefreshFrameUses() };

        // Pipelines and resources stay. Only the order depends on what a frame brings in.
        if ( hasOtherUses || mNeedsPlan || mCompiledFor != optimizations ) {
            mExecutionPlan = mCompiler.MakePlan( mPasses, mResources, optimizations );
            mCompiledFor = optimizations;
            mNeedsPlan = false;
        }

        const auto undeclaredUses{ GetUndeclaredUseCount() };

        // Everything after this sees only the passes that record something.
        FindIdlePasses();
        mFramePlan = mPlanner.Plan( mExecutionPlan, mPasses, mResources, optimizations );
        mStatistics.mPlanMilliseconds = lap();

        const auto *heap{ mDevice->GetDescriptorHeap() };
        auto layout{ heap ? heap->GetPipelineLayout() : rhi::PipelineLayoutHandle{} };
        const bool isObserved{ mGraphs && mFlags.Has( FrameGraphFlagsBits::EnableHooks ) };

        mRecorder.Record( mFramePlan, FGFrameContext{
            .mResources = mResources,
            .mBlackboard = mBlackboard,
            .mOptimizations = optimizations,
            .mDevice = mDevice,
            .mLayout = layout.GetPtr(),
            .mProfiler = mGpuProfiler,
            .mGpuView = mGpuView,
            .mObserver = isObserved ? mGraphs->GetObserver( *this ) : nullptr,
        } );
        mStatistics.mRecordMilliseconds = lap();

        mReadbacks.WaitFor( mRecorder.Submit( mFramePlan ) );
        mStatistics.mSubmitMilliseconds = lap();

        // A pass bound a resource it never declared. Order and cull again from the next
        // frame on, so that resource's producers are kept and stay ahead of the pass.
        mNeedsPlan |= GetUndeclaredUseCount() != undeclaredUses;

        ReleaseUnusedImports();
        SwapTextures();
    }

    static auto HaveSameUses( const FGResourceUses &previous, const FGResourceUses &current ) -> bool {
        return previous.size() == current.size() && eastl::all_of( current.begin(), current.end(), [&previous]( const auto &entry ) {
            const auto old{ previous.find( entry.first ) };
            return old != previous.end() && old->second.mAccess == entry.second.mAccess && old->second.mStages == entry.second.mStages;
        } );
    }

    auto FrameGraph::RefreshFrameUses() -> bool {
        MKT_BEGIN_PROFILER();

        bool areOthers{};
        mResources.ResolveLists();

        mPasses.ForEach( [&]( FGPass &pass ) {
            if ( pass.mListUses.empty() ) {
                return;
            }

            pass.mPreviousFrameUses.swap( pass.mFrameUses );
            pass.mFrameUses.clear();

            const auto add{ [&]( const FGListUse &use, const FGResourceHandle handle ) {
                AddPassUse( pass, pass.mFrameUses, mResources.Get( mResources.GetStorage( handle ) ), use.mStage, use.mAccess );
            } };

            for ( core::usize index{}; pass.mIsAlive && index < pass.mListUses.size(); ++index ) {
                const auto &use{ pass.mListUses[index] };

                if ( use.mType == FGResourceType::eBuffer ) {
                    for ( const auto buffer: mResources.GetBuffers( { use.mList } ) ) {
                        add( use, buffer.mHandle );
                    }

                    continue;
                }

                for ( const auto texture: mResources.GetTextures( { use.mList } ) ) {
                    add( use, texture.mHandle );
                }
            }

            areOthers |= !HaveSameUses( pass.mPreviousFrameUses, pass.mFrameUses );
        } );

        return areOthers;
    }

    auto FrameGraph::FindIdlePasses() -> void {
        MKT_BEGIN_PROFILER();

        mStatistics.mIdlePassCount = 0;

        mPasses.ForEach( [this]( FGPass &pass ) {
            pass.mHasRecorded = false;
            pass.mStatistics.mCommands = {};

            if ( pass.mRunsWhen && pass.mIsAlive && !pass.mIsCulled ) {
                pass.mHasWork = pass.mRunsWhen();
                mStatistics.mIdlePassCount += pass.mHasWork ? 0u : 1u;
            }
        } );
    }

    auto FrameGraph::ReleaseUnusedImports() -> void {
        const auto released{ mResources.ReleaseUnusedImports() };

        if ( released.empty() ) {
            return;
        }

        mPasses.ForEach( [&released]( FGPass &pass ) {
            for ( const auto handle: released ) {
                pass.mUndeclaredUses.erase( handle );
            }
        } );
    }

    auto FrameGraph::SwapTextures() -> void {
        for ( const auto &swap: mTextureSwaps ) {
            const auto *pass{ mPasses.Find( swap.mPass ) };

            // A skipped pass wrote nothing, so the history stays where it is. One of a module that this graph has none of isn't there.
            if ( pass && pass->mHasRecorded ) {
                mResources.SwapResourceStorage( swap.mFirst.mHandle, swap.mSecond.mHandle );
            }
        }
    }

    auto FrameGraph::ExecuteReadbacks() -> void {
        MKT_BEGIN_PROFILER();
        mReadbacks.Run( mRecorder.GetCompletedFrame(), mBlackboard, mResources );
    }

    // =================================================
    // While it runs
    // =================================================

    auto FrameGraph::EnablePass( const eastl::string_view name ) -> void {
        if ( auto *pass{ mPasses.Find( name ) } ) {
            pass->mIsAlive = true;
            return;
        }

        MKT_CORE_LOGGER_WARN( "Pass '{}' does not exist", name );
    }

    auto FrameGraph::DisablePass( const eastl::string_view name ) -> void {
        if ( auto *pass{ mPasses.Find( name ) } ) {
            pass->mIsAlive = false;
            return;
        }

        MKT_CORE_LOGGER_WARN( "Pass '{}' does not exist", name );
    }

    auto FrameGraph::SetPassQueue( const eastl::string_view name, const rhi::QueueType queue ) -> void {
        auto *pass{ mPasses.Find( name ) };

        if ( !pass ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "Cannot set the queue of unknown pass '{}'.", name ) );
        }

        const auto type{ pass->mType };

        if ( IsVideoPass( type ) && queue != GetDefaultQueue( type ) ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "Pass '{}' ( {} ) only runs on its own video queue.", pass->mName.c_str(), GetPassTypeName( type ) ) );
        }

        if ( !IsVideoPass( type ) && queue != rhi::QueueType::eGraphics && queue != rhi::QueueType::eCompute && queue != rhi::QueueType::eTransfer ) {
            MKT_THROW_INVALID_ARGUMENT( "Graph passes run on the graphics, compute or transfer queue." );
        }

        // What each queue can record, as Daxa checks its tasks' queues.
        const bool computeFits{ queue != rhi::QueueType::eCompute || IsComputeQueuePass( type ) };
        const bool transferFits{ queue != rhi::QueueType::eTransfer || type == FGPassType::eTransfer };

        if ( !computeFits || !transferFits ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "Pass '{}' ( {} ) cannot run on the {} queue.",
                pass->mName.c_str(), GetPassTypeName( type ), queue == rhi::QueueType::eCompute ? "compute" : "transfer" ) );
        }

        mNeedsPlan |= pass->mQueue != queue;
        pass->mQueue = queue;
    }

    auto FrameGraph::SetOptimizations( const FGOptimizations optimizations ) -> void {
        mOptimizations = optimizations;
    }

    auto FrameGraph::GetFrameOptimizations() const -> FGOptimizations {
        const auto *graphics{ mDevice->GetQueue( rhi::QueueType::eGraphics ) };
        const auto *compute{ mDevice->GetQueue( rhi::QueueType::eCompute ) };

        // A compute queue that is the graphics one under another name overlaps nothing.
        const bool hasCompute{ compute && compute != graphics };
        const bool isMeasuredAlone{ mGpuProfiler && mGpuProfiler->IsMeasuringAlone() };

        return hasCompute && !isMeasuredAlone ? mOptimizations : mOptimizations & ~FGOptimizationBits::AsyncCompute;
    }

    auto FrameGraph::SetGpuProfiler( GpuProfiler &profiler, const core::u32 view ) -> void {
        mGpuProfiler = MKT_ADDRESSOF( profiler );
        mGpuView = view;
    }

    // =================================================
    // Questions
    // =================================================

    auto FrameGraph::ForEachPass( const eastl::function<void( const FGPass & )> &visit ) const -> void {
        mPasses.ForEach( [&visit]( const FGPass &pass ) {
            visit( pass );
        } );
    }

    auto FrameGraph::IsBindless() const -> bool {
        return mDevice->GetDescriptorHeap() != nullptr;
    }

    auto FrameGraph::GetFlags() const -> FrameGraphFlags {
        return mFlags;
    }

    auto FrameGraph::GetOptimizations() const -> FGOptimizations {
        return mOptimizations;
    }

    auto FrameGraph::IsPassPresent( const eastl::string_view name ) const -> bool {
        return mPasses.Find( name ) != nullptr;
    }

    auto FrameGraph::FindPass( const eastl::string_view name ) const -> const FGPass * {
        return mPasses.Find( name );
    }

    auto FrameGraph::GetTexture( const FGTextureHandle texture ) const -> rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        return mResources.Get( texture.mHandle ).mResource;
    }

    auto FrameGraph::GetBuffer( const FGBufferHandle buffer ) const -> rhi::BufferHandle {
        MKT_BEGIN_PROFILER();
        return mResources.Get( buffer.mHandle ).mResource;
    }

    auto FrameGraph::GetUndeclaredUseCount() const -> core::usize {
        core::usize count{};

        mPasses.ForEach( [&count]( const FGPass &pass ) {
            count += pass.mUndeclaredUses.size();
        } );

        return count;
    }

    auto FrameGraph::GetGpuView() const -> core::u32 {
        return mGpuView;
    }

    auto FrameGraph::GetGpuProfiler() const -> GpuProfiler * {
        return mGpuProfiler;
    }

    auto FrameGraph::GetBlackboard() -> core::Blackboard & {
        return mBlackboard;
    }

    auto FrameGraph::GetBlackboard() const -> const core::Blackboard & {
        return mBlackboard;
    }

    auto FrameGraph::GetStatistics() const -> FrameGraphStatistics {
        auto statistics{ mStatistics };
        const auto recorded{ mRecorder.GetStatistics() };
        const auto &schedule{ mFramePlan.mSchedule };

        statistics.mGraphicsDeviceName = mDevice->GetDeviceName();
        statistics.mPassCount = mPasses.GetCount();
        statistics.mExecutedPassCount = recorded.mPassCount;
        statistics.mWorkloadSwitchCount = recorded.mWorkloadSwitchCount;
        statistics.mCommands = recorded.mCommands;
        statistics.mGraphicsApi = mDevice->GetGraphicsApi();
        statistics.mCulledPassCount = mExecutionPlan.mCulledPassCount;
        statistics.mGraphicsBatchCount = schedule.GetBatchCount( rhi::QueueType::eGraphics );
        statistics.mAsyncComputePassCount = schedule.GetPassCount( rhi::QueueType::eCompute );
        statistics.mAsyncComputeWindowCount = schedule.GetBatchCount( rhi::QueueType::eCompute );
        statistics.mGpuMemoryAllocated = mDevice->GetMemoryUsage();
        statistics.mGpuMemoryTotal = mDevice->GetMemoryTotal();
        statistics.mGpuMemoryAvailable = mDevice->GetMemoryAvailable();
        statistics.mProcessGpuMemory = mDevice->GetProcessMemoryUsage();
        statistics.mTransients = mResources.GetTransients().GetStatistics();

        mResources.ForEach( [&statistics]( const FGResource &resource ) {
            switch ( resource.mType ) {
                case FGResourceType::ePipeline:
                    ++statistics.mPipelineCount;
                    break;
                case FGResourceType::eTexture:
                    ++statistics.mImageCount;
                    break;
                case FGResourceType::eBuffer:
                    ++statistics.mBufferCount;
                    break;
                default:
                    break;
            }
        } );

        return statistics;
    }

    // =================================================
    // What tools see of a graph
    // =================================================

    auto FrameGraphList::Add( const FrameGraph &graph ) -> void {
        const std::scoped_lock lock{ mMutex };
        mGraphs.push_back( MKT_ADDRESSOF( graph ) );
    }

    auto FrameGraphList::Remove( const FrameGraph &graph ) -> void {
        const std::scoped_lock lock{ mMutex };
        mGraphs.erase( eastl::remove( mGraphs.begin(), mGraphs.end(), MKT_ADDRESSOF( graph ) ), mGraphs.end() );
    }

    auto FrameGraphList::ForEach( const eastl::function<void( const FrameGraph & )> &visit ) const -> void {
        const std::scoped_lock lock{ mMutex };

        for ( const auto *graph: mGraphs ) {
            if ( graph->HasRun() ) {
                visit( *graph );
            }
        }
    }

    auto FrameGraphList::Observe( const FrameGraph *graph, IFrameGraphObserver *observer ) -> void {
        const std::scoped_lock lock{ mMutex };
        mObserved = graph;
        mObserver = observer;
    }

    auto FrameGraphList::GetObserver( const FrameGraph &graph ) const -> IFrameGraphObserver * {
        const std::scoped_lock lock{ mMutex };
        return mObserved == MKT_ADDRESSOF( graph ) ? mObserver : nullptr;
    }

    auto FrameGraph::HasRun() const -> bool {
        return !mFramePlan.mPasses.empty();
    }

    auto FrameGraph::GetLastFrame() const -> core::u64 {
        return mLastFrame;
    }

    auto FrameGraph::GetRevision() const -> core::u64 {
        // Each only counts up, so their sum changes whenever one of them does.
        return mPlanner.GetScheduleCount() + mExecutionPlan.mVersion + mResources.GetTransients().GetStatistics().mPlacementCount;
    }

    static auto GetState( const FGPass &pass ) -> FGPassState {
        return !pass.mIsAlive ? FGPassState::eDisabled : pass.mIsCulled ? FGPassState::eUnused : FGPassState::eIdle;
    }

    static auto AddOnce( eastl::vector<core::u32> &indices, const core::u32 index ) -> void {
        if ( eastl::find( indices.begin(), indices.end(), index ) == indices.end() ) {
            indices.push_back( index );
        }
    }

    /** What is known about a resource apart from its uses. */
    static auto DescribeStorage( const FGResource &resource, FGSnapshotResource &result ) -> void {
        result.mType = resource.mType;

        if ( !resource.mResource ) {
            return;
        }

        if ( resource.mType == FGResourceType::eTexture ) {
            const auto &texture{ *core::checked_cast<const rhi::ITexture *>( resource.mResource.GetPtr() ) };
            result.mSize = { texture.GetWidth(), texture.GetHeight(), texture.GetDepth() };
            result.mMipCount = texture.GetMipLevelCount();
            result.mFormat = texture.GetFormat();
            result.mBytes = texture.GetStorageSizeBytes();
        }
        else if ( resource.mType == FGResourceType::eBuffer ) {
            result.mBytes = core::checked_cast<const rhi::IBuffer *>( resource.mResource.GetPtr() )->GetSizeBytes();
        }
    }

    auto FrameGraph::ListShaders( const FGPass &pass ) const -> eastl::vector<FGSnapshotShader> {
        eastl::vector<FGSnapshotShader> shaders{};

        for ( const auto handle: pass.mPipelines ) {
            if ( !mShaderLibrary ) {
                continue;
            }

            const auto &description{ std::get<FGPipelineDescription>( mResources.Get( handle ).mDescription ) };

            for ( const auto &[stage, uri]: description.mShaders ) {
                const auto entryPoint{ description.mEntryPoints.find( stage ) };
                FGSnapshotShader shader{
                    .mPath = mShaderLibrary->Resolve( uri.GetPath() ),
                    .mStage = stage,
                    .mEntryPoint = entryPoint == description.mEntryPoints.end() ? eastl::string{ "main" } : entryPoint->second,
                };

                const bool isListed{ eastl::any_of( shaders.begin(), shaders.end(), [&]( const FGSnapshotShader &other ) {
                    return other.mPath == shader.mPath && other.mEntryPoint == shader.mEntryPoint;
                } ) };

                if ( !isListed ) {
                    shaders.push_back( eastl::move( shader ) );
                }
            }
        }

        // The map has no order of its own.
        eastl::stable_sort( shaders.begin(), shaders.end(), []( const FGSnapshotShader &one, const FGSnapshotShader &other ) {
            return one.mStage < other.mStage;
        } );
        return shaders;
    }

    auto FrameGraph::MakeSnapshot( const ankerl::unordered_dense::set<eastl::string> &recentPasses ) const -> FrameGraphSnapshot {
        MKT_BEGIN_PROFILER();

        FrameGraphSnapshot snapshot{};
        ankerl::unordered_dense::map<FGResourceHandle, core::u32> latest{}; // by storage: its newest place in the snapshot
        const auto kNone{ FGSnapshotResource::kNone };
        const auto &transients{ mResources.GetTransients() };
        const auto &schedule{ mFramePlan.mSchedule };

        const auto resolve{ [this]( const FGResourceHandle handle ) {
            return mResources.GetStorage( handle );
        } };

        const auto add{ [&]( const FGResourceHandle handle, const core::u32 writer ) {
            const auto index{ static_cast<core::u32>( snapshot.mResources.size() ) };
            const auto previous{ latest.find( handle ) };
            const auto placement{ transients.GetPlacement( handle ) };
            const auto &source{ mResources.Get( handle ) };
            FGSnapshotResource resource{ .mName = source.mName, .mHandle = handle };
            resource.mIsImported = source.mIsImported;
            DescribeStorage( source, resource );

            if ( placement ) {
                resource.mIsTransient = true;
                resource.mBlock = placement->mBlock;
                resource.mOffset = placement->mOffset;
                resource.mBytes = placement->mSize;
                resource.mFirstPass = placement->mLifetime.mFirst;
                resource.mLastPass = placement->mLifetime.mLast;
            }

            resource.mWriter = writer;
            resource.mPrevious = previous == latest.end() ? kNone : previous->second;
            snapshot.mResources.push_back( eastl::move( resource ) );
            latest[handle] = index;
            return index;
        } };

        for ( core::u32 index{}; index < mFramePlan.mPasses.size(); ++index ) {
            const auto &pass{ *mFramePlan.mPasses[index] };
            const bool hasRun{ IsPassExecutable( pass ) || ( GetState( pass ) == FGPassState::eIdle && recentPasses.contains( pass.mName ) ) };
            FGSnapshotPass result{
                .mName = pass.mName,
                .mGroup = pass.mGroup,
                .mType = pass.mType,
                .mState = hasRun ? FGPassState::eRan : GetState( pass ),
                .mPolicy = pass.mExecutionPolicy,
                .mOutputSize = GetPassOutputSize( pass, mResources ),
                .mFile = pass.mSourceLocation.file_name(),
                .mLine = pass.mSourceLocation.line(),
                .mShaders = ListShaders( pass ),
            };

            if ( index < schedule.mBatchOfPass.size() && schedule.mBatchOfPass[index] >= 0 ) {
                result.mQueue = schedule.mBatches[schedule.mBatchOfPass[index]].mQueue;
            }

            // Views of one texture count as one use of it.
            eastl::vector<core::u32> reads{};
            eastl::vector<core::u32> writes{};
            ankerl::unordered_dense::map<FGResourceHandle, core::u32> stages{};

            for ( const auto *usages: { MKT_ADDRESSOF( pass.mUses ), MKT_ADDRESSOF( pass.mFrameUses ) } ) {
                for ( const auto &[handle, usage]: *usages ) {
                    AddOnce( IsWriteAccess( usage.mAccess ) ? writes : reads, resolve( handle ) );

                    for ( const auto stage: usage.mStages ) {
                        stages[resolve( handle )] |= 1u << static_cast<core::u32>( stage );
                    }
                }
            }

            for ( const auto handle: pass.mUndeclaredUses ) {
                AddOnce( reads, resolve( handle ) );
            }

            // The maps have no order of their own.
            eastl::sort( reads.begin(), reads.end() );
            eastl::sort( writes.begin(), writes.end() );

            for ( const auto handle: reads ) {
                const auto found{ latest.find( handle ) };
                const auto read{ found == latest.end() ? add( handle, kNone ) : found->second };
                result.mReads.push_back( read );
                result.mReadStages.push_back( stages[handle] );

                if ( hasRun ) {
                    snapshot.mResources[read].mReaders.push_back( index );
                }
            }

            // What didn't run wrote nothing.
            for ( const auto handle: hasRun ? writes : eastl::vector<core::u32>{} ) {
                result.mWrites.push_back( add( handle, index ) );
                result.mWriteStages.push_back( stages[handle] );
            }

            snapshot.mPasses.push_back( eastl::move( result ) );
        }

        for ( const auto &[handle, index]: latest ) {
            auto &resource{ snapshot.mResources[index] };
            resource.mIsOutput = mResources.Get( handle ).mIsOutput;
            snapshot.mKeptBytes += resource.mIsTransient || resource.mIsImported ? 0 : resource.mBytes;
        }

        snapshot.mRequestedBytes = transients.GetStatistics().mRequestedBytes;
        snapshot.mCommittedBytes = transients.GetStatistics().mCommittedBytes;
        snapshot.mBlockSizes = transients.GetBlockSizes();
        return snapshot;
    }
}// namespace mikoto::graphics
