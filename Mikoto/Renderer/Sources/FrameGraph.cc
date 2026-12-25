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
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <taskflow/taskflow.hpp>

#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>
#include <Renderer/Core/ShaderLibrary.hh>
#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Core/DotGraph.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Timer.hh>
#include <Core/Types.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/Path.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Memory/Allocator.hh>
#include <Memory/FreeListAllocator.hh>
#include <Memory/MemoryArena.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Core/RenderSystem.hh>

#include <Threading/TaskService.hh>
#include <Threading/Utility.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::asset;
    using namespace mikoto::memory;
    using namespace mikoto::material;
    using namespace mikoto::filesystem;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    // Null for a pass that was never registered, such as a history swap whose
    // pass belongs to a module this graph configuration left out.
    auto FGStatisticsManager::GetNode( eastl::string_view name ) -> FGNodeStatistics * {
        MKT_BEGIN_PROFILER();
        const auto node{ mGraphNodes.find( eastl::string{ name.data(), name.size() } ) };
        return node != mGraphNodes.end() ? MKT_ADDRESSOF( node->second ) : nullptr;
    }

    auto FGStatisticsManager::GetNode( eastl::string_view name ) const -> const FGNodeStatistics * {
        MKT_BEGIN_PROFILER();
        const auto node{ mGraphNodes.find( eastl::string{ name.data(), name.size() } ) };
        return node != mGraphNodes.end() ? MKT_ADDRESSOF( node->second ) : nullptr;
    }

    auto FGStatisticsManager::RegisterNode( eastl::string_view name ) -> FGNodeStatistics * {
        MKT_BEGIN_PROFILER();
        return MKT_ADDRESSOF( mGraphNodes[name.data()] );
    }

    auto FGStatisticsManager::GetStatistics() const -> const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> & {
        MKT_BEGIN_PROFILER();
        return mGraphNodes;
    }

    FGReadbackManager::FGReadbackManager( core::Blackboard &blackboard, FGResourceManager &manager )
        : mBlackboard{ MKT_ADDRESSOF( blackboard ) }, mResourceManager{ MKT_ADDRESSOF( manager ) } {
    }

    auto FGReadbackManager::ExecuteCallbacks( core::u64 fenceValue ) -> void {
        MKT_BEGIN_PROFILER();
        auto it{ mReadbackTasks.begin() };

        while ( it != mReadbackTasks.end() ) {
            auto &pair{ *it };

            if ( !pair.second.mIsReady && fenceValue >= pair.second.mFenceValue ) {
                pair.second.mCallback( *mBlackboard, *mResourceManager );
                pair.second.mIsReady = true;

                if ( !pair.second.mRunsEveryFrame ) {
                    it = mReadbackTasks.erase( it );
                }
                else {
                    ++it;
                }
            }
            else {
                ++it;
            }
        }
    }

    auto FGReadbackManager::UpdateTaskFenceValue( core::u32 taskID, core::u64 fenceValue ) -> void {
        MKT_BEGIN_PROFILER();
        MKT_ASSERT( mReadbackTasks.contains( taskID ), "Task with specified ID does not exist" );

        if ( mReadbackTasks[taskID].mIsReady ) {
            mReadbackTasks[taskID].mIsReady = false;
            mReadbackTasks[taskID].mFenceValue = fenceValue;
        }
    }

    auto FGReadbackManager::RegisterCallback( const FGReadbackTask::Callback &callback, bool runEveryFrame ) -> core::u32 {
        MKT_BEGIN_PROFILER();
        const core::u32 taskID{ mNextTaskID++ };
        mReadbackTasks[taskID] = FGReadbackTask{
            .mCallback = callback,
            .mRunsEveryFrame = runEveryFrame,
        };

        return taskID;
    }

    FrameGraph::FrameGraph( renderer::rhi::IGpuDevice *device, ShaderLibrary *library )
        : mDevice{ device }, mShaderLibrary{ library } {
        MKT_BEGIN_PROFILER();
        mNodeControl = eastl::make_unique<FGNodeControl>();
        mResourceManager = eastl::make_unique<FGResourceManager>( mDevice );
        mReadbackManager = eastl::make_unique<FGReadbackManager>( mBlackboard, *mResourceManager );
        mTransients = eastl::make_unique<FGTransientAllocator>( mDevice );
        mBindless = mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BindlessDescriptorTables );

        if ( mBindless ) {
            CreateBindlessTable();
        }

        mFence = mDevice->CreateFence( mFenceValue++ );

        // Command lists and queue timelines are created when a batch first needs them.
        mRecorder = eastl::make_unique<FGTaskRecorder>( mDevice );

        mStatisticsManager = eastl::make_unique<FGStatisticsManager>();

        mScheduler = eastl::make_unique<FGScheduler>( mDevice );
        mGraphCompiler = eastl::make_unique<FGCompiler>( mDevice );
    }

    FrameGraph::~FrameGraph() {
        // Pipeline variants build on workers that use this graph's device, shader library and layout.
        for ( const auto &build: mPipelineBuilds ) {
            build.wait();
        }
    }

    auto FrameGraph::CreateBindlessTable() -> void {
        // Every graph pipeline uses the same bindless layout and table.
        auto layoutDescription{ rhi::DescriptorTableLayoutDescription{}
            .SetVisibility( rhi::ShaderFlagsBits::All )
            .SetRegisterSpace( MKT_DEFAULT_REGISTER_SPACE )
            .AddBindlessItem( rhi::BindlessLayoutItem::Samplers( MKT_SAMPLER_BINDING, 1024 ) )
            .AddBindlessItem( rhi::BindlessLayoutItem::TextureSRV( MKT_TEXTURE_SRV_BINDING, 4096 ) )
            .AddBindlessItem( rhi::BindlessLayoutItem::TextureUAV( MKT_TEXTURE_UAV_BINDING, 4096 ) )
            .AddBindlessItem( rhi::BindlessLayoutItem::RawBufferSRV( MKT_STRUCTURED_SRV_BINDING, 4096 ) )
            .AddBindlessItem( rhi::BindlessLayoutItem::RawBufferUAV( MKT_STRUCTURED_UAV_BINDING, 4096 ) ) };

        const bool rayTracingPipelines{
            mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
            mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines )
        };
        const bool rayQueries{
            mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayQueries ) &&
            mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayQueries )
        };
        if ( rayTracingPipelines || rayQueries ) {
            layoutDescription.AddBindlessItem( rhi::BindlessLayoutItem::AccelerationStructure( MKT_ACCELERATION_STRUCTURE_BINDING, 4096 ) );
        }

        mDescriptorAllocator = eastl::make_unique<FrameGraphDescriptorAllocator>(
            mDevice, mDevice->CreateDescriptorTableLayout( layoutDescription ) );
        mPipelineLayout = mDevice->CreatePipelineLayout( rhi::PipelineLayoutCreateDescription{}
            .AddBindingLayout( mDescriptorAllocator->GetBindlessLayout() ) );
    }

    auto FrameGraph::IsBindless() const -> bool {
        return mBindless;
    }

    auto FrameGraph::GetNodeControl() -> FGNodeControl & {
        return *mNodeControl;
    }

    auto FrameGraph::Compile() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mExecutionPlan = mGraphCompiler->Compile( *this );
        mFramePassOrder = mExecutionPlan->mSortedPasses;
        mFrameOrderDirty = true;
        mReportsFrameOrder = true;

        // Static declarations only; PrepareFrameResources refines this once
        // per-frame declarations exist (mFrameOrderDirty is set above).
        CullUnusedPasses();

#if !defined( NDEBUG )
        DumpHierarchy();
#endif
    }

    auto FrameGraph::PrepareResources( const FGResourcePreparationCallback &prepare ) -> void {
        if ( !mExecutionPlan ) {
            MKT_THROW_RUNTIME_ERROR( "Frame graph must be compiled before resource preparation." );
        }
        mResourceManager->ResolveImports();
        FGResourcePreparationContext context{ *mResourceManager };
        prepare( context, mBlackboard );
    }

    auto FrameGraph::ProcessReadbackTasks( core::u64 submissionFenceValue ) -> void {
        MKT_BEGIN_PROFILER();
        auto it{ mReadbackTasks.begin() };

        while ( it != mReadbackTasks.end() ) {
            if ( !it->mHasBeenRegistered ) {
                it->mHasBeenRegistered = true;
                it->mTaskID = mReadbackManager->RegisterCallback( it->mTask, it->mRunsPerFrame );
            }

            // Wait for the command list containing the copy, not the next
            // unused timeline value.
            mReadbackManager->UpdateTaskFenceValue( it->mTaskID, submissionFenceValue );

            if ( !it->mRunsPerFrame ) {
                // Runs only once, delete to not
                // update submission fence value again
                it = mReadbackTasks.erase( it );
            }
            else {
                ++it;
            }
        }
    }

    auto FrameGraph::ExecuteReadbacks() -> void {
        MKT_BEGIN_PROFILER();
        const core::u64 currentValue{ mFence->GetCompletionValue() };
        mReadbackManager->ExecuteCallbacks( currentValue );
    }

    auto FrameGraph::SetExecutionPolicy( eastl::string_view passName, FGExecutionPolicy policy ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mNodeControl->mNodes.contains( passName.data() ) ) {
            MKT_CORE_LOGGER_WARN( "Pass '{}' does not exist", passName.data() );
            return;
        }

        mNodeControl->mNodes[passName.data()].mExecutionPolicy = policy;
    }

    auto FrameGraph::DisablePass( eastl::string_view passName ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mNodeControl->mNodes.contains( passName.data() ) ) {
            MKT_CORE_LOGGER_WARN( "Pass '{}' does not exist", passName.data() );
            return;
        }

        mNodeControl->mNodes[passName.data()].mIsAlive = false;
    }

    auto FrameGraph::EnablePass( eastl::string_view passName ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mNodeControl->mNodes.contains( passName.data() ) ) {
            MKT_CORE_LOGGER_WARN( "Pass '{}' does not exist", passName.data() );
            return;
        }

        mNodeControl->mNodes[passName.data()].mIsAlive = true;
    }

    auto FrameGraph::SetPassCullingEnabled( bool enabled ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mPassCullingEnabled == enabled ) {
            return;
        }

        mPassCullingEnabled = enabled;

        if ( mExecutionPlan ) {
            CullUnusedPasses();
        }
    }

    auto FrameGraph::MarkOutput( FGTextureHandle handle ) -> void {
        MKT_BEGIN_PROFILER();

        if ( handle.mHandle == 0 ) {
            return;
        }

        // Views share dependencies with their storage image.
        const auto storage{ mNodeControl->mTextureStorage.find( handle.mHandle ) };
        mNodeControl->mOutputs.insert( storage != mNodeControl->mTextureStorage.end() ? storage->second : handle.mHandle );
        mFrameOrderDirty = true;
    }

    auto FrameGraph::MarkOutput( FGBufferHandle handle ) -> void {
        MKT_BEGIN_PROFILER();

        if ( handle.mHandle == 0 ) {
            return;
        }

        mNodeControl->mOutputs.insert( handle.mHandle );
        mFrameOrderDirty = true;
    }

    auto FrameGraph::SetPassKeepAlive( eastl::string_view passName, bool keepAlive ) -> void {
        MKT_BEGIN_PROFILER();
        const auto pass{ mNodeControl->mNodes.find( eastl::string{ passName.data(), passName.size() } ) };

        if ( pass == mNodeControl->mNodes.end() ) {
            MKT_CORE_LOGGER_WARN( "Pass '{}' does not exist", eastl::string{ passName.data(), passName.size() }.c_str() );
            return;
        }

        pass->second.mKeepAlive = keepAlive;

        if ( mExecutionPlan ) {
            CullUnusedPasses();
        }
    }

    auto FrameGraph::SetPassQueue( eastl::string_view passName, rhi::QueueType queue ) -> void {
        const eastl::string name{ passName.data(), passName.size() };
        const auto pass{ mNodeControl->mNodes.find( name ) };

        if ( pass == mNodeControl->mNodes.end() ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "Cannot set the queue of unknown pass '{}'.", name.c_str() ) );
        }

        const auto type{ pass->second.mType };

        if ( IsVideoPass( type ) && queue != GetDefaultQueue( type ) ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "Pass '{}' ( {} ) only runs on its own video queue.", name.c_str(), GetPassTypeName( type ) ) );
        }

        if ( !IsVideoPass( type ) && queue != rhi::QueueType::eGraphics && queue != rhi::QueueType::eCompute && queue != rhi::QueueType::eTransfer ) {
            MKT_THROW_INVALID_ARGUMENT( "Graph passes run on the graphics, compute or transfer queue." );
        }

        // What each queue can record, as Daxa checks its tasks' queues.
        const bool computeFits{ queue != rhi::QueueType::eCompute || IsComputeQueuePass( type ) };
        const bool transferFits{ queue != rhi::QueueType::eTransfer || type == FGPassType::eTransfer };

        if ( !computeFits || !transferFits ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format( "Pass '{}' ( {} ) cannot run on the {} queue.",
                name.c_str(), GetPassTypeName( type ), queue == rhi::QueueType::eCompute ? "compute" : "transfer" ) );
        }

        pass->second.mQueue = queue;
    }

    auto FrameGraph::GetPassQueue( eastl::string_view passName ) const -> rhi::QueueType {
        const auto pass{ mNodeControl->mNodes.find( eastl::string{ passName.data(), passName.size() } ) };
        return pass == mNodeControl->mNodes.end() ? rhi::QueueType::eInvalid : pass->second.mQueue;
    }

    // Graph-created textures get every usage their tasks declare, so a description cannot
    // miss one: a depth attachment created without depth usage is invalid in every API.
    auto FrameGraph::AddDeclaredTextureUsage( const FGTaskUse &use ) -> void {
        const auto found{ mNodeControl->mResources.find( use.mHandle ) };

        if ( found == mNodeControl->mResources.end() || found->second.mIsImported ) {
            return;
        }

        if ( auto *description{ eastl::any_cast<rhi::TextureCreateDescription>( &found->second.mDescription ) } ) {
            description->mUsage |= GetTextureUsage( use.mStage, use.mAccess );
        }
    }

    auto FrameGraph::AddTask( const FGTask &task, std::source_location source ) -> void {
        MKT_BEGIN_PROFILER();

        if ( task.GetName().empty() || !task.GetCallback() ) {
            MKT_THROW_INVALID_ARGUMENT( "A graph task needs a name and an Executes callback." );
        }

        FrameGraphPass &node{ CreatePassNode( task.GetName(), task.GetPassType(), task.GetCallback(), source ) };
        FGNodeBuilder builder{ node, *mNodeControl, mResourceManager.get() };

        // Declaration order is dependency order: each use links to the current
        // version of its resource, exactly as the uses were listed.
        for ( const auto &use: task.GetUses() ) {
            switch ( use.mType ) {
                case FGResourceType::eTexture:
                    builder.UseResource( FGTextureHandle{ .mHandle = use.mHandle }, use.mStage, use.mAccess );
                    AddDeclaredTextureUsage( use );

                    if ( use.mSwitches ) {
                        for ( const auto stage: { FGPipelineStage::ePixelShader, FGPipelineStage::eCopy } ) {
                            AddDeclaredTextureUsage( FGTaskUse{ .mHandle = use.mHandle, .mType = use.mType, .mStage = stage, .mAccess = FGResourceAccess::eRead } );
                        }

                        node.mSwitchableTargets.push_back( use.mHandle );
                    }

                    break;

                case FGResourceType::eBuffer:
                    builder.UseResource( FGBufferHandle{ .mHandle = use.mHandle }, use.mStage, use.mAccess );
                    break;

                case FGResourceType::eAccelerationStructure:
                    builder.UseResource( FGAccelerationStructureHandle{ .mHandle = use.mHandle }, use.mStage, use.mAccess );
                    break;

                case FGResourceType::eDenoiser:
                    builder.UseResource( FGDenoiserHandle{ .mHandle = use.mHandle }, use.mStage, use.mAccess );
                    break;

                default:
                    MKT_THROW_INVALID_ARGUMENT( "Graph tasks declare textures, buffers, acceleration structures and denoisers." );
            }
        }

        SetPassQueue( task.GetName(), task.GetQueue() );
        node.mRunsWhen = task.GetWorkCondition();

        if ( task.IsKeptAlive() ) {
            SetPassKeepAlive( task.GetName(), true );
        }
    }

    auto FrameGraph::CreatePassNode( eastl::string_view name, FGPassType type, FGTask::ExecuteCallback execute,
        std::source_location source ) -> FrameGraphPass & {
        MKT_BEGIN_PROFILER();
        const eastl::string key{ name.data(), name.size() };

        if ( !mNodeControl->mNodes.contains( key ) ) {
            mNodeControl->mPassOrder.emplace_back( key );
        }

        FrameGraphPass &node{ mNodeControl->mNodes[key] = FrameGraphPass{
                                  .mName{ key },
                                  .mGroup{ mPassGroup },
                                  .mDebugLabel{ string::Format( "Pass: {}", key.c_str() ) },
                                  .mSourceLocation = source,
                                  .mType = type,
                                  .mExecuteCallback = eastl::move( execute ),
                              } };

        ( void )mStatisticsManager->RegisterNode( name );

        // Adding a pass can move every pass in memory; the frame passes are rebuilt with the order.
        mFrameOrderDirty = true;
        return node;
    }

    auto FrameGraph::IsPassCulled( eastl::string_view passName ) const -> bool {
        MKT_BEGIN_PROFILER();
        const auto pass{ mNodeControl->mNodes.find( eastl::string{ passName.data(), passName.size() } ) };
        return pass != mNodeControl->mNodes.end() && pass->second.mIsCulled;
    }

    auto FrameGraph::GetCulledPassCount() const -> core::u32 {
        return mCulledPassCount;
    }

    auto FrameGraph::DumpHierarchy() -> void {
        MKT_BEGIN_PROFILER();
        core::DotGraph graph{ "FrameGraph dependencies" };
        ankerl::unordered_dense::map<eastl::string_view, core::DotGraph::NodeID> nodes{};
        eastl::vector<eastl::string_view> names{};
        names.reserve( mNodeControl->mNodes.size() );
        nodes.reserve( mNodeControl->mNodes.size() );

        for ( const auto &entry: mNodeControl->mNodes ) {
            names.emplace_back( entry.first.data(), entry.first.size() );
        }

        // Hash-table iteration order is not a stable dump order. Sort names
        // and dependencies so captures can be compared without unrelated noise.
        eastl::sort( names.begin(), names.end() );

        for ( const auto name: names ) {
            const auto &pass{ mNodeControl->mNodes.at( eastl::string{ name.data(), name.size() } ) };
            auto label{ eastl::string{ name.data(), name.size() } };

            if ( !pass.mIsAlive ) {
                label += "\n[inactive]";
            }

            if ( pass.mIsCulled ) {
                label += "\n[culled]";
            }

            nodes.emplace( name, graph.AddNode( { label.data(), label.size() } ) );
        }

        eastl::vector<eastl::string_view> dependencies{};

        for ( const auto name: names ) {
            const auto &pass{ mNodeControl->mNodes.at( eastl::string{ name.data(), name.size() } ) };
            dependencies.clear();

            for ( const auto &dependency: pass.mDependsOn ) {
                dependencies.emplace_back( dependency.data(), dependency.size() );
            }

            eastl::sort( dependencies.begin(), dependencies.end() );

            for ( const auto dependency: dependencies ) {
                auto source{ nodes.find( dependency ) };

                if ( source == nodes.end() ) {
                    // A dump requested before compilation can contain an
                    // unresolved dependency; make that visible instead of
                    // inserting a pass into the real graph or dropping the edge.
                    auto label{ eastl::string{ dependency.data(), dependency.size() } };
                    label += "\n[missing pass]";
                    source = nodes.emplace( dependency, graph.AddNode( { label.data(), label.size() } ) ).first;
                }
                // An arrow means the destination depends on the source.
                ( void )graph.AddEdge( source->second, nodes.at( name ) );
            }
        }

        graph.Dump();
    }

    auto FrameGraph::IsPassPresent( eastl::string_view passName ) const -> bool {
        MKT_BEGIN_PROFILER();
        return mNodeControl->mNodes.contains( passName.data() );
    }

    auto FrameGraph::GetNodeControl() const -> const FGNodeControl & {
        MKT_BEGIN_PROFILER();
        return *mNodeControl;
    }

    auto FrameGraph::GetStatistics() const -> FrameGraphStatistics {
        FrameGraphStatistics statistics{};
        statistics.mGraphicsDeviceName = mDevice->GetDeviceName();
        statistics.mPassCount = core::as<core::u32>( mNodeControl->mNodes.size() );
        statistics.mExecutedPassCount = mExecutedPassCount;
        statistics.mWorkloadSwitchCount = mWorkloadSwitchCount;
        statistics.mPlanMilliseconds = mPlanMilliseconds;
        statistics.mRecordMilliseconds = mRecordMilliseconds;
        statistics.mSubmitMilliseconds = mSubmitMilliseconds;
        statistics.mGraphicsApi = mDevice->GetGraphicsApi();
        statistics.mCulledPassCount = mCulledPassCount;
        statistics.mIdlePassCount = mIdlePassCount;
        statistics.mGraphicsBatchCount = mSchedule.GetBatchCount( rhi::QueueType::eGraphics );
        statistics.mAsyncComputePassCount = mSchedule.GetPassCount( rhi::QueueType::eCompute );
        statistics.mAsyncComputeWindowCount = mSchedule.GetBatchCount( rhi::QueueType::eCompute );
        statistics.mGpuMemoryAllocated = mDevice->GetMemoryUsage();
        statistics.mGpuMemoryTotal = mDevice->GetMemoryTotal();
        statistics.mGpuMemoryAvailable = mDevice->GetMemoryAvailable();
        statistics.mProcessGpuMemory = mDevice->GetProcessMemoryUsage();

        if ( mRecordedThisFrame ) {
            for ( const auto &batch: mSchedule.mBatches ) {
                statistics.mCommands += batch.mCommands->GetStatistics();
            }
        }

        for ( const auto &[handle, node]: mNodeControl->mResources ) {
            switch ( mResourceManager->Get( handle ).mType ) {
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
        }

        return statistics;
    }
    auto FrameGraph::GetStatisticsManager() const -> const FGStatisticsManager & {
        MKT_BEGIN_PROFILER();
        return *mStatisticsManager;
    }

    auto FrameGraph::SetPassGroup( const eastl::string_view group ) -> void {
        mPassGroup = group;
    }

    auto FrameGraph::SetGpuProfiler( GpuProfiler &profiler, const core::u32 view ) -> void {
        mGpuProfiler = MKT_ADDRESSOF( profiler );
        mGpuView = view;
    }

    auto FrameGraph::GetGpuView() const -> core::u32 {
        return mGpuView;
    }

    auto FrameGraph::GetGpuProfiler() const -> GpuProfiler * {
        return mGpuProfiler;
    }

    auto FrameGraph::GetDescriptorTable() const -> rhi::DescriptorTableHandle {
        return GetDescriptorAllocator().GetDescriptorTable();
    }

    auto FrameGraph::GetDescriptorAllocator() -> FrameGraphDescriptorAllocator & {
        return const_cast<FrameGraphDescriptorAllocator &>( std::as_const( *this ).GetDescriptorAllocator() );
    }

    auto FrameGraph::GetDescriptorAllocator() const -> const FrameGraphDescriptorAllocator & {
        if ( !mDescriptorAllocator ) {
            MKT_THROW_LOGIC_ERROR( "This frame graph has no bindless table; bind resources by slot." );
        }

        return *mDescriptorAllocator;
    }

    auto FrameGraph::GetTexture( FGTextureHandle handle ) const -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        return mResourceManager->Get( handle.mHandle ).mResource;
    }

    auto FrameGraph::GetBuffer( FGBufferHandle handle ) const -> renderer::rhi::BufferHandle {
        MKT_BEGIN_PROFILER();
        return mResourceManager->Get( handle.mHandle ).mResource;
    }

    auto FrameGraph::GetBlackboard() const -> const core::Blackboard & {
        MKT_BEGIN_PROFILER();
        return mBlackboard;
    }

    auto FrameGraph::Create( renderer::rhi::IGpuDevice *device, ShaderLibrary *shaderLibrary ) -> eastl::unique_ptr<FrameGraph> {
        MKT_BEGIN_PROFILER_NAMED();
        return eastl::make_unique<FrameGraph>( device, shaderLibrary );
    }

    auto FrameGraph::RegisterReadback( FGReadbackTask::Callback && execute, bool runEveryFrame ) -> void {
        MKT_BEGIN_PROFILER();
        mReadbackTasks.emplace_back( ReadbackTask{
            .mTask = eastl::move( execute ),
            .mRunsPerFrame = runEveryFrame,
            .mHasBeenRegistered = false,
        } );
    }
}// namespace mikoto::renderer
