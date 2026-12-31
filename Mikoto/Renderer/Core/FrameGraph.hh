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
// Refs:
// https://stoleckipawel.dev/posts/frame-graph-theory/
// https://stoleckipawel.dev/posts/frame-graph-build-it/
// https://stoleckipawel.dev/posts/frame-graph-advanced/
// https://stoleckipawel.dev/posts/frame-graph-production/
// https://traverse.nl/blog/render-graph-101/#dead-stripping
// =================================================

#ifndef MIKOTO_RENDERER_CORE_FRAME_GRAPH_HH
#define MIKOTO_RENDERER_CORE_FRAME_GRAPH_HH

#include <source_location>

#include <ankerl/unordered_dense.h>

#include <EASTL/fixed_hash_map.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/unordered_map.h>
#include <EASTL/vector.h>

#include <taskflow/taskflow.hpp>

#include <Assets/AssetRegistryService.hh>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Resource.hh>
#include <Core/Types.hh>

#include <Memory/Allocator.hh>
#include <Memory/FreeListAllocator.hh>
#include <Memory/MemoryArena.hh>

#include <Renderer/Core/FrameGraphBatches.hh>
#include <Renderer/Core/FrameGraphCompiler.hh>
#include <Renderer/Core/FrameGraphPass.hh>
#include <Renderer/Core/FrameGraphResourceManager.hh>
#include <Renderer/Core/FrameGraphScheduler.hh>
#include <Renderer/Core/FrameGraphSnapshot.hh>
#include <Renderer/Core/FrameGraphTask.hh>
#include <Renderer/Core/FrameGraphTaskRecorder.hh>
#include <Renderer/Core/FrameGraphTransients.hh>
#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Core/GpuProfiler.hh>
#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/Descriptor.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    class ShaderLibrary;

    // Ref:
    // https://stoleckipawel.dev/posts/frame-graph-theory/
    // https://godotengine.org/article/rendering-acyclic-graph/
    // https://levelup.gitconnected.com/organizing-gpu-work-with-directed-acyclic-graphs-f3fd5f2c2af3
    // https://ipotrick.github.io/site/blogs/practical-efficient-rendergraphs/#the-problem-gpu-execution-and-barriers

    class ComputeContext;
    class GeneralContext;
    class PassContext;
    class RasterContext;
    class RayTracingContext;
    class ShaderContext;
    class TransferContext;
    class VideoDecodeContext;
    class VideoEncodeContext;

    /** A graph's last frame, for the Stats panel. */
    struct FrameGraphStatistics {
        eastl::string_view mGraphicsDeviceName{};
        rhi::GraphicsAPI mGraphicsApi{ rhi::GraphicsAPI::eInvalid };

        rhi::CommandListStatistics mCommands{};

        core::u32 mPassCount{};
        core::u32 mExecutedPassCount{};
        core::u32 mPipelineCount{};
        core::u32 mImageCount{};
        core::u32 mBufferCount{};

        /**
         * Changes between draws, dispatches and copies on the graphics queue in the last frame.
         * Each one is a subchannel switch: the GPU drains the queue before the new kind of work.
         */
        core::u32 mWorkloadSwitchCount{};

        /** CPU time of the last frame's Execute(): up to the first command, recording, submission. */
        core::f64 mPlanMilliseconds{};
        core::f64 mRecordMilliseconds{};
        core::f64 mSubmitMilliseconds{};

        // Scheduling of the last frame.
        core::u32 mCulledPassCount{};
        core::u32 mIdlePassCount{}; /**< Passes left out of the last frame: they had no work ( FGTask::RunsWhen ). */
        core::u32 mGraphicsBatchCount{};
        core::u32 mAsyncComputePassCount{};
        core::u32 mAsyncComputeWindowCount{};

        /** Device memory in bytes: allocated by the engine, and the adapter's total and free. */
        core::usize mGpuMemoryAllocated{};
        core::usize mGpuMemoryTotal{};
        core::usize mGpuMemoryAvailable{};
        rhi::ProcessGpuMemory mProcessGpuMemory{};
    };

    /** A pass's last frame, and its times since the graph was made. */
    struct FGNodeStatistics {
        rhi::CommandListStatistics mCommands{};

        // Per call to Execute(...) not the total
        core::u32 mDrawCallCount{};
        core::u32 mDispatchCallCount{};

        core::u32 mTextureSRVCount{};
        core::u32 mTextureUAVCount{};

        core::u32 mBufferSRVCount{};
        core::u32 mBufferUAVCount{};

        /**
         * CPU time spent in the pass callback,
         * in milliseconds (not GPU time).
         */
        core::u64 mExecutionCount{};
        core::f64 mMaxExecutionTime{};
        core::f64 mMinExecutionTime{};
        core::f64 mLastExecutionTime{};
    };

    /** Collects the statistics of every pass. */
    class FGStatisticsManager {
    public:
        explicit FGStatisticsManager() = default;

        MKT_NODISCARD auto GetNode( eastl::string_view name ) -> FGNodeStatistics *;
        MKT_NODISCARD auto GetNode( eastl::string_view name ) const -> const FGNodeStatistics *;

        MKT_NODISCARD auto RegisterNode( eastl::string_view name ) -> FGNodeStatistics *;

        MKT_NODISCARD auto GetStatistics() const -> const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> &;

    private:
        // unique_ptr for stable ptrs
        ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> mGraphNodes{};
    };

    /** Data on its way back from the GPU Device, and what to do with it. */
    struct FGReadbackTask {
        using Callback = eastl::function<void( core::Blackboard &, const FGResourceManager & )>;
        Callback mCallback{};
        core::u64 mFenceValue{};

        /**
         * It starts as ready so we can update
         * the fence value for the first submission
         */
        bool mIsReady{ true };
        bool mRunsEveryFrame{ false };
    };

    /** Manages GPU to CPU readbacks */
    class FGReadbackManager final {
    public:
        static constexpr core::u32 kMaxReadbacks{ 15 };

        explicit FGReadbackManager( core::Blackboard &blackboard, FGResourceManager &manager );

        auto ExecuteCallbacks( core::u64 fenceValue ) -> void;

        auto UpdateTaskFenceValue( core::u32 taskID, core::u64 fenceValue ) -> void;
        auto RegisterCallback( const FGReadbackTask::Callback &callback, bool runEveryFrame = false ) -> core::u32;

    private:
        core::Blackboard *mBlackboard{};
        FGResourceManager *mResourceManager{};
        ankerl::unordered_dense::map<core::u32, FGReadbackTask> mReadbackTasks{};
        core::u32 mNextTaskID{ 1 };
    };

    /** The passes and resources a graph holds. */
    struct FGNodeControl final : public core::INonCopyable, core::INonMoveable {
        ankerl::unordered_dense::map<eastl::string, FrameGraphPass> mNodes;
        ankerl::unordered_dense::map<FGResourceHandle, FGNodeResource> mResources;

        eastl::vector<eastl::string> mPassOrder{};
        ankerl::unordered_dense::set<FGResourceHandle> mOutputs{};
        ankerl::unordered_dense::set<FGResourceHandle> mFrameImports{};
        ankerl::unordered_dense::set<FGResourceHandle> mUsedFrameImports{};
        ankerl::unordered_dense::map<FGResourceHandle, FGResourceHandle> mTextureStorage{};

        // Declared so the type is not an aggregate: `FGNodeControl{}` must not
        // aggregate-initialise the non-copyable bases.
        FGNodeControl() = default;

        auto Clear() -> void;
    };

    /** Records what a pass reads and writes. Pass setup goes through FGTask, which uses this. */
    class FGNodeBuilder final {
    public:
        explicit FGNodeBuilder( FrameGraphPass &node, FGNodeControl &control, FGResourceManager *resources = nullptr, bool frameResources = false );

        auto UseResource( FGBufferHandle handle, FGPipelineStage state, FGResourceAccess access ) -> void;
        auto UseResource( FGTextureHandle handle, FGPipelineStage state, FGResourceAccess access ) -> void;
        auto UseResource( FGDenoiserHandle handle, FGPipelineStage stage, FGResourceAccess access ) -> void;
        auto UseResource( FGAccelerationStructureHandle handle, FGPipelineStage state, FGResourceAccess access ) -> void;

        MKT_NODISCARD auto ImportBuffer( rhi::BufferHandle buffer ) -> FGBufferHandle;

        // Resources that other graphs use in the same frame: the last use is remembered with them, not with this graph.
        MKT_NODISCARD auto ImportBuffer( const eastl::shared_ptr<FGSharedBufferStorage> &storage ) -> FGBufferHandle;
        MKT_NODISCARD auto ImportTexture( const eastl::shared_ptr<FGSharedTextureStorage> &storage ) -> FGTextureHandle;

        MKT_NODISCARD auto ImportTexture( rhi::TextureHandle view, FGTextureHandle storage ) -> FGTextureHandle;

        /** @param initialUsage What its owner left it in. A texture with contents needs it, or they are lost. */
        MKT_NODISCARD auto ImportTexture( rhi::TextureHandle texture, const rhi::ResourceUsage &initialUsage = {} ) -> FGTextureHandle;

    private:
        // [Internal usage]
        auto TrackRead( FGResourceHandle handle ) -> void;
        auto TrackWrite( FGResourceHandle handle ) -> void;
        auto TrackConcurrentWrite( FGResourceHandle handle ) -> void;
        auto UseResource( FGResourceHandle handle, FGPipelineStage stage, FGResourceAccess access, FGResourceType type ) -> void;

    private:
        FrameGraphPass *mGraphNode{};
        FGNodeControl *mNodeControl{};
        FGResourceManager *mResources{};

        bool mFrameResources{};
    };

    using FGResourcePreparationCallback = eastl::function<void( FGResourcePreparationContext &, core::Blackboard & )>;

    
    /**
     * The passes of a frame and the resources between them. It orders the passes, places barriers, shares memory
     * between resources that don't live at the same time, and spreads work over the queues.
     */
    class FrameGraph final {
    public:
        explicit FrameGraph( rhi::IGpuDevice *device, ShaderLibrary *shaderLibrary, FrameGraphFlags flags );

        /** Resolves imports and cooks CPU data before rendering, without GPU commands.
         * Buffer replacements retain the graph's normal retirement and access history.
         * @param prepare Callback for CPU extraction and resource sizing. Uploads and
         * compute work must remain in passes executed by Execute().
         */
        auto PrepareResources( const FGResourcePreparationCallback &prepare ) -> void;

        /** Orders the passes and plans barriers, memory and queues. Needed after passes were added. */
        auto Compile() -> void;

        /** Records and submits the frame. */
        auto Execute() -> void;

        /** Calls back with data that arrived from the GPU Device. */
        auto ExecuteReadbacks() -> void;

        /** Also wakes a pass that waits for it ( FGTask::RunsWhenWoken ). */
        auto EnablePass( eastl::string_view passName ) -> void;

        /** The pass is skipped until it is enabled again, without compiling the graph anew. */
        auto DisablePass( eastl::string_view passName ) -> void;

        auto SetPassCullingEnabled( bool enabled ) -> void;

        /** Keeps the passes that lead to this resource. Without an output, culling drops them. */
        auto MarkOutput( FGBufferHandle handle ) -> void;
        auto MarkOutput( FGTextureHandle handle ) -> void;

        auto SetPassKeepAlive( eastl::string_view passName, bool keepAlive ) -> void;

        /** Has the graph's work timed, as one view of the profiler. Without it nothing is. */
        auto SetGpuProfiler( GpuProfiler &profiler, core::u32 view ) -> void;

        auto SetAsyncComputeEnabled( bool enabled ) -> void;
        auto SetPassReorderingEnabled( bool enabled ) -> void;
        auto SetBarrierGroupingEnabled( bool enabled ) -> void;
        auto SetWorkloadBatchingEnabled( bool enabled ) -> void;
        auto SetReadBarrierMergingEnabled( bool enabled ) -> void;
        auto SetFineGrainedBarriersEnabled( bool enabled ) -> void;

        auto SetPassQueue( eastl::string_view passName, rhi::QueueType queue ) -> void;
        auto SetFrameResourceSetup( eastl::string_view passName, FGFrameResourceSetup setup ) -> void;

        auto SwapTexturesAfterPass( eastl::string_view passName, FGTextureHandle first, FGTextureHandle second ) -> void;

        /** Calls back once the GPU Device finished this frame, a few frames later. */
        auto RegisterReadback( FGReadbackTask::Callback &&execute, bool runEveryFrame = false ) -> void;

        auto SetTransientAliasingEnabled( bool enabled ) -> void;

        auto AddFrameResourceSetup( eastl::string_view passName, FGFrameResourceSetup setup ) -> void;
        auto AddTask( const FGTask &task, std::source_location source = std::source_location::current() ) -> void;

        auto DumpHierarchy() -> void;

        /**
         * The last frame as plain values, for whoever shows the graph.
         * @param recentPasses Without work they are described as if they had run.
         */
        MKT_NODISCARD auto MakeSnapshot( const ankerl::unordered_dense::set<eastl::string> &recentPasses = {} ) const -> FrameGraphSnapshot;

        /** Another value whenever a snapshot would look different, apart from times. */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

        /** Whether there is a last frame to show. */
        MKT_NODISCARD auto HasRun() const -> bool;

        /** RenderSystem::GetFrameIndex of the last frame it ran in. */
        MKT_NODISCARD auto GetLastFrame() const -> core::u64;

        MKT_NODISCARD auto IsAsyncComputeEnabled() const -> bool;
        MKT_NODISCARD auto IsPassReorderingEnabled() const -> bool;
        MKT_NODISCARD auto IsBarrierGroupingEnabled() const -> bool;
        MKT_NODISCARD auto IsWorkloadBatchingEnabled() const -> bool;
        MKT_NODISCARD auto IsReadBarrierMergingEnabled() const -> bool;
        MKT_NODISCARD auto IsFineGrainedBarriersEnabled() const -> bool;
        MKT_NODISCARD auto IsPassCulled( eastl::string_view passName ) const -> bool;
        MKT_NODISCARD auto IsPassPresent( eastl::string_view passName ) const -> bool;
        MKT_NODISCARD auto GetPassQueue( eastl::string_view passName ) const -> rhi::QueueType;

        MKT_NODISCARD auto IsBindless() const -> bool;

        /** What modules ask before they register something that only debug outputs need. */
        MKT_NODISCARD auto GetFlags() const -> FrameGraphFlags;

        MKT_NODISCARD auto GetAsyncComputePassCount() const -> core::u32;
        MKT_NODISCARD auto GetAsyncComputeWindowCount() const -> core::u32;

        MKT_NODISCARD auto GetBatchCount() const -> core::u32;
        MKT_NODISCARD auto GetCulledPassCount() const -> core::u32;

        MKT_NODISCARD auto GetNodeControl() -> FGNodeControl &;

        /** The graph's view in GPU profiles ( GpuView::mID ). */
        MKT_NODISCARD auto GetGpuView() const -> core::u32;
        MKT_NODISCARD auto GetGpuProfiler() const -> GpuProfiler *;
        MKT_NODISCARD auto GetStatistics() const -> FrameGraphStatistics;
        MKT_NODISCARD auto GetNodeControl() const -> const FGNodeControl &;
        MKT_NODISCARD auto GetStatisticsManager() const -> const FGStatisticsManager &;

        MKT_NODISCARD auto GetBuffer( FGBufferHandle handle ) const -> rhi::BufferHandle;
        MKT_NODISCARD auto GetTexture( FGTextureHandle handle ) const -> rhi::TextureHandle;


        MKT_NODISCARD auto GetBlackboard() const -> const core::Blackboard &;

        /** Brings a buffer that others own into the graph. */
        MKT_NODISCARD auto ImportBuffer( rhi::BufferHandle handle ) -> FGBufferHandle;

        /**
         * Brings a texture that others own into the graph.
         * @param initialUsage What its owner left it in. A texture with contents needs it, or they are lost.
         */
        MKT_NODISCARD auto ImportTexture( rhi::TextureHandle handle, const rhi::ResourceUsage &initialUsage = {} ) -> FGTextureHandle;
        MKT_NODISCARD auto ImportTexture( const filesystem::Path &path ) -> FGTextureHandle;

        MKT_NODISCARD auto ImportBuffer( eastl::string_view name, FGBufferImportSource source ) -> FGBufferHandle;

        MKT_NODISCARD auto ImportAccelerationStructure( eastl::string_view name, FGAccelerationImportSource source ) -> FGAccelerationStructureHandle;

        MKT_NODISCARD auto Create( const FGBufferDescription &desc ) -> FGBufferHandle;
        MKT_NODISCARD auto Create( const FGTextureDescription &desc ) -> FGTextureHandle;
        MKT_NODISCARD auto Create( const FGSamplerDescription &desc ) -> FGSamplerHandle;
        MKT_NODISCARD auto Create( const FGPipelineDescription &desc ) -> FGPipelineHandle;
        MKT_NODISCARD auto Create( const FGDenoiserDescription &desc ) -> FGDenoiserHandle;
        MKT_NODISCARD auto Create( const FGAccelerationStructureDescription &desc ) -> FGAccelerationStructureHandle;

        MKT_NODISCARD auto CreateShaderTable( FGPipelineHandle pipeline ) -> FGShaderTableHandle;

        /** Makes a texture that only lives within a frame. Its memory is shared with others of that kind. */
        MKT_NODISCARD auto CreateTransient( const FGTextureDescription &desc ) -> FGTextureHandle;

        MKT_NODISCARD auto GetTransientStatistics() const -> const FGTransientStatistics &;

        template<typename T, typename... Args>
        MKT_NODISCARD auto GetOrCreate( Args &&...args ) -> T & {
            MKT_BEGIN_PROFILER();
            if ( mBlackboard.Contains<T>() ) {
                return mBlackboard.Get<T>();
            }

            return mBlackboard.Add<T>( eastl::forward<Args>( args )... );
        }

        template<typename T>
        MKT_NODISCARD auto GetData() const -> const T & {
            MKT_BEGIN_PROFILER();
            return mBlackboard.Get<T>();
        }

        template<typename T>
        MKT_NODISCARD auto Exists() const -> bool {
            MKT_BEGIN_PROFILER();
            return mBlackboard.Contains<T>();
        }

        /** The shared module data, for helpers that resolve their own inputs from it. */
        MKT_NODISCARD auto GetBlackboard() -> core::Blackboard & {
            return mBlackboard;
        }

        /** Blackboard data registered by an earlier module, or null. */
        template<typename T>
        MKT_NODISCARD auto TryGetData() const -> const T * {
            MKT_BEGIN_PROFILER();
            return mBlackboard.TryGet<T>();
        }

        /** @param flags What it has besides what a picture needs. What the program wants of every graph comes on top. */
        MKT_NODISCARD static auto Create( renderer::rhi::IGpuDevice *device, ShaderLibrary *shaderLibrary, FrameGraphFlags flags = {} ) -> eastl::unique_ptr<FrameGraph>;

        ~FrameGraph();

    private:
        // [Internal types]
        friend class FGCompiler;

        struct ReadbackTask {
            core::u32 mTaskID{};
            FGReadbackTask::Callback mTask{};

            bool mRunsPerFrame{};
            bool mHasBeenRegistered{};
        };

        struct TextureSwap {
            eastl::string mPass{};
            FGTextureHandle mFirst{};
            FGTextureHandle mSecond{};
        };

        // The barrier group of a frame pass ( PlanBarrierGroups ): the pass that records the
        // barriers of every member and, for that pass, where the group ends in the frame order.
        struct BarrierGroup {
            core::u32 mFirst{};
            core::u32 mEnd{};
        };

    private:
        // [Internal usage]

        /** Creates (or replaces) the graph node behind a task. */
        auto AddDeclaredTextureUsage( const FGTaskUse &use ) -> void;
        auto CreatePassNode( eastl::string_view name, eastl::string_view group, FGPassType type, FGTask::ExecuteCallback execute, std::source_location source ) -> FrameGraphPass&;


        // Frame declarations (FrameGraphImports.cc): per-frame uses, frame order, culling.
        auto PrepareFrameResources() -> void;
        auto BuildFramePassOrder() -> void;
        auto OrderPassesByLevel() -> void;
        auto RefreshFramePasses() -> void;
        auto CullUnusedPasses() -> void;
        auto RetireFrameImports() -> void;

        // Barriers: groups the passes whose barriers are recorded together, and gives each
        // read the scope of the run of reads it starts or continues.
        auto PlanBarrierGroups() -> void;
        auto PlanReadGroups() -> void;

        // Transients: placed for the current frame order and schedule; their access
        // history restarts every frame.
        auto UpdateTransientResources() -> void;
        auto ResetTransientHistories() -> void;

        // Recording (FrameGraphExecution.cc): graphics records the frame order; other
        // batches take their resources at their start and return them at their end.
        auto RecordBatches() -> void;

        /** Records one pass; returns the kind of work it recorded ( FGWorkload ). */
        auto RecordPass( core::u32 index, const FGBatch &batch ) -> FGWorkload;
        auto UpdateStatistics( const FrameGraphPass &pass, const rhi::CommandListStatistics &work, core::f64 elapsed ) -> void;

        /** Lets the observer see what a pass wrote. */
        auto ShowWrites( const FrameGraphPass &pass, rhi::ICommandList &commands ) -> void;

        auto BindResources( rhi::ICommandList &commands ) -> void;
        auto EnterBatch( FGBatch &batch, rhi::ICommandList &graphics ) -> void;
        auto LeaveBatch( FGBatch &batch, rhi::ICommandList &graphics ) -> void;
        auto SubmitResourceBarriers( core::u32 index, rhi::ICommandList &commands ) -> void;

        // After recording: submission, history swaps and fence-based retirement.
        auto SubmitBatches() -> void;
        auto ApplyTextureSwaps() -> void;
        auto ProcessReadbackTasks( core::u64 submissionFenceValue ) -> void;

        /** Asks this frame's passes whether they have work ( FGTask::RunsWhen ). */
        auto FindIdlePasses() -> void;

        // The compiler schedules these factories; creation stays with the graph.
        MKT_NODISCARD auto CreateResource( FGResourceType type, FGNodeResource &node, rhi::PipelineHandle pipeline = {} ) -> core::Ref<core::Resource>;
        MKT_NODISCARD auto CreatePipeline( const FGPipelineDescription &description ) -> rhi::PipelineHandle;

        // The shaders of the pipelines that a pass bound, each once.
        MKT_NODISCARD auto ListShaders( const FrameGraphPass &pass ) const -> eastl::vector<FGSnapshotShader>;

        // Pipeline layout and vertex input of a fixed-slot pipeline (graphs without bindless tables).
        MKT_NODISCARD auto CreateExplicitLayout( const FGPipelineDescription &description ) -> rhi::PipelineLayoutHandle;
        MKT_NODISCARD auto CreateInputLayout( const FGPipelineDescription &description, const rhi::ShaderModuleHandle &vertex ) -> rhi::InputLayoutHandle;

        // The access history every use of a resource goes through; views resolve to their storage.
        MKT_NODISCARD auto GetAccessHistory( FGResourceHandle handle ) const -> const FGBarrierHistory *;

        MKT_NODISCARD auto GetUndeclaredUseCount() const -> core::usize;

        // Planning: what the batch planner sees of each frame-order pass.
        MKT_NODISCARD auto GetPlanPasses() const -> eastl::vector<FGPlanPass>;

        MKT_NODISCARD auto IsPassExecutable( const FrameGraphPass &pass ) const -> bool;

        // Async compute is enabled and the device has a compute queue apart from graphics.
        MKT_NODISCARD auto IsAsyncComputeActive() const -> bool;

        /** Of the largest texture a pass writes; zero for one that writes none. */
        MKT_NODISCARD auto GetOutputSize( const FrameGraphPass &pass ) const -> core::uint2;

        MKT_NODISCARD auto GetFirstBatchUse( const FGBatch &batch, FGResourceHandle handle ) const -> FGBarrierHistory;

    private:
        rhi::IGpuDevice *mDevice{};
        ShaderLibrary *mShaderLibrary{};
        FrameGraphFlags mFlags{};

        core::Blackboard mBlackboard{};

        // Execution plan
        core::Ref<FGExecutionPlan> mExecutionPlan{};
        eastl::unique_ptr<FGNodeControl> mNodeControl{};

        // Management
        eastl::unique_ptr<FGScheduler> mScheduler{};
        eastl::unique_ptr<FGTaskRecorder> mRecorder{};
        eastl::unique_ptr<FGCompiler> mGraphCompiler{};

        // Resources.
        eastl::unique_ptr<FGResourceManager> mResourceManager{};
        eastl::unique_ptr<FGReadbackManager> mReadbackManager{};

        // Memory shared between passes whose resources never live at the same time.
        eastl::unique_ptr<FGTransientAllocator> mTransients{};
        eastl::vector<FGResourceHandle> mTransientHandles{};

        rhi::PipelineLayoutHandle mPipelineLayout{};// The bindless layout; empty without bindless tables.
        bool mBindless{};

        // Statistics
        core::u32 mExecutedPassCount{};
        core::u32 mWorkloadSwitchCount{};
        core::f64 mPlanMilliseconds{};
        core::f64 mRecordMilliseconds{};
        core::f64 mSubmitMilliseconds{};
        bool mRecordedThisFrame{};

        GpuProfiler *mGpuProfiler{};
        IFrameGraphObserver *mObserver{}; /**< of this frame */
        core::u32 mGpuView{};
        eastl::unique_ptr<FGStatisticsManager> mStatisticsManager{};

        eastl::vector<ReadbackTask> mReadbackTasks{};
        eastl::vector<eastl::string> mFramePassOrder{};
        bool mHasFrameResourceSetup{};
        bool mFrameOrderDirty{ true };
        bool mReportsFrameOrder{};// The next order is logged; set by Compile().

        // Counts frame order rebuilds; transient lifetimes are positions in one order.
        core::u64 mFrameOrderVersion{};

        // The frame order as passes, and each pass's explicit dependencies as earlier positions,
        // so the per-frame work looks nothing up by name. Rebuilt with the order; adding a pass
        // moves the passes in memory and marks the order dirty.
        eastl::vector<FrameGraphPass *> mFramePasses{};
        eastl::vector<eastl::vector<core::u32>> mFrameDependencies{};

        // The last batch plan and its input: an equal input reuses it.
        eastl::vector<FGPlanPass> mPlannedPasses{};
        FGSchedule mPlannedSchedule{};
        bool mHasPlan{};
        core::u64 mPlanVersion{}; /**< Counts new plans. */
        core::u64 mLastFrame{};
        bool mPassReorderingEnabled{ true };
        bool mWorkloadBatchingEnabled{ true };

        // Dead-pass culling state.
        bool mPassCullingEnabled{};
        core::u32 mCulledPassCount{};
        core::u32 mIdlePassCount{};
        core::usize mUndeclaredUseCount{};

        eastl::vector<TextureSwap> mTextureSwaps{};

        // Completion of every batch of a submitted frame.
        core::u64 mFenceValue{};
        rhi::FenceHandle mFence{};

        // This frame's batches, rebuilt every Execute() from the frame order.
        bool mAsyncComputeEnabled{};
        bool mIsMeasuredAlone{}; /**< The profiler keeps passes apart in this frame. */
        FGSchedule mSchedule{};

        // Read groups still open while PlanReadGroups walks the frame, by access history.
        bool mReadBarrierMergingEnabled{ true };
        ankerl::unordered_dense::map<const FGBarrierHistory *, FGBarrierHistory> mOpenReadGroups{};

        // This frame's barrier groups by frame pass, and the uses of the group being built by access history.
        bool mBarrierGroupingEnabled{ true };
        bool mFineGrainedBarriers{};
        eastl::vector<BarrierGroup> mBarrierGroups{};
        ankerl::unordered_dense::map<const FGBarrierHistory *, FGBarrierHistory> mBarrierGroupUses{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_HH
