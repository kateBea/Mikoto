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

#include <future>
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
#include <Renderer/Core/FrameGraphDescriptorAllocator.hh>
#include <Renderer/Core/FrameGraphPass.hh>
#include <Renderer/Core/FrameGraphResourceManager.hh>
#include <Renderer/Core/FrameGraphScheduler.hh>
#include <Renderer/Core/FrameGraphTask.hh>
#include <Renderer/Core/FrameGraphTaskRecorder.hh>
#include <Renderer/Core/FrameGraphTransients.hh>
#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Core/GpuQueryProfiler.hh>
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
    class VideoContext;

    struct FrameGraphStatistics {
        eastl::string_view mGraphicsDeviceName{};
        rhi::GraphicsAPI mGraphicsApi{ rhi::GraphicsAPI::eInvalid };

        rhi::CommandListStatistics mCommands{};

        core::u32 mPassCount{};
        core::u32 mExecutedPassCount{};
        core::u32 mPipelineCount{};
        core::u32 mImageCount{};
        core::u32 mBufferCount{};

        // Changes between draws, dispatches and copies on the graphics queue in the last frame.
        // Each one is a subchannel switch: the GPU drains the queue before the new kind of work.
        core::u32 mWorkloadSwitchCount{};

        // Scheduling of the last frame.
        core::u32 mCulledPassCount{};
        core::u32 mGraphicsBatchCount{};
        core::u32 mAsyncComputePassCount{};
        core::u32 mAsyncComputeWindowCount{};

        // Device memory in bytes: allocated by the engine, and the adapter's total and free.
        core::usize mGpuMemoryAllocated{};
        core::usize mGpuMemoryTotal{};
        core::usize mGpuMemoryAvailable{};
        rhi::ProcessGpuMemory mProcessGpuMemory{};
    };

    struct FGNodeStatistics {
        rhi::CommandListStatistics mCommands{};

        // Per call to Execute(...) not the total
        core::u32 mDrawCallCount{};
        core::u32 mDispatchCallCount{};

        core::u32 mTextureSRVCount{};
        core::u32 mTextureUAVCount{};

        core::u32 mBufferSRVCount{};
        core::u32 mBufferUAVCount{};

        // CPU time spent in the pass callback,
        // in milliseconds (not GPU time).
        core::u64 mExecutionCount{};
        core::f64 mMaxExecutionTime{};
        core::f64 mMinExecutionTime{};
        core::f64 mLastExecutionTime{};

        bool mExecutedThisFrame{};
    };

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

    struct FGReadbackTask {
        using Callback = eastl::function<void( core::Blackboard &, const FGResourceManager & )>;
        Callback mCallback{};
        core::u64 mFenceValue{};

        // It starts as ready so we can update
        // the fence value for the first submission
        bool mIsReady{ true };
        bool mRunsEveryFrame{ false };
    };

    // Manages GPU to CPU readbacks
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

    class FGNodeBuilder final {
    public:
        explicit FGNodeBuilder( FrameGraphPass &node, FGNodeControl &control,
            FGResourceManager *resources = nullptr, bool frameResources = false );

        /** Imports an existing image, deduplicated within the graph. Frame setup
         * imports remain live while declared and retire by submission fence;
         * static setup imports remain live for the graph's lifetime. initialUsage
         * seeds only the first observation of an externally produced image.
         */
        MKT_NODISCARD auto ImportTexture( rhi::TextureHandle texture,
            const rhi::ResourceUsage &initialUsage = {} ) -> FGTextureHandle;
        /** Imports a sampling view over storage already imported in this graph.
         * Descriptors use the view; dependencies/barriers conservatively cover the
         * entire storage image, including other planes and subresources.
         */
        MKT_NODISCARD auto ImportTexture( rhi::TextureHandle view, FGTextureHandle storage ) -> FGTextureHandle;
        MKT_NODISCARD auto ImportBuffer( rhi::BufferHandle buffer ) -> FGBufferHandle;

        auto UseResource( FGTextureHandle handle, FGPipelineStage state, FGResourceAccess access ) -> void;
        auto UseResource( FGBufferHandle handle, FGPipelineStage state, FGResourceAccess access ) -> void;
        auto UseResource( FGAccelerationStructureHandle handle, FGPipelineStage state, FGResourceAccess access ) -> void;
        auto UseResource( FGDenoiserHandle handle, FGPipelineStage stage, FGResourceAccess access ) -> void;


    private:
        auto UseResource( FGResourceHandle handle, FGPipelineStage stage, FGResourceAccess access, FGResourceType type ) -> void;
        auto TrackRead( FGResourceHandle handle ) -> void;
        auto TrackWrite( FGResourceHandle handle ) -> void;
        auto TrackConcurrentWrite( FGResourceHandle handle ) -> void;

    private:
        FrameGraphPass *mGraphNode{};
        FGNodeControl *mNodeControl{};
        FGResourceManager *mResources{};
        bool mFrameResources{};
    };

    using FGResourcePreparationCallback = eastl::function<void( FGResourcePreparationContext &, core::Blackboard & )>;

    class FrameGraph final {
    public:
        explicit FrameGraph( rhi::IGpuDevice *device, ShaderLibrary *shaderLibrary );

        /** Waits for the pipeline variants still building ( BuildPipelineVariant ). */
        ~FrameGraph();

        /** Resolves imports and cooks CPU data before rendering, without GPU commands.
         * Buffer replacements retain the graph's normal retirement and access history.
         * @param prepare Callback for CPU extraction and resource sizing. Uploads and
         * compute work must remain in passes executed by Execute().
         */
        auto PrepareResources( const FGResourcePreparationCallback &prepare ) -> void;

        auto Compile() -> void;
        auto Execute() -> void;

        auto ExecuteReadbacks() -> void;

        auto SetExecutionPolicy( eastl::string_view passName, FGExecutionPolicy policy ) -> void;

        auto DisablePass( eastl::string_view passName ) -> void;
        auto EnablePass( eastl::string_view passName ) -> void;

        /** Enables dead-pass culling: passes whose writes can never reach a graph
         * output are skipped. Roots are passes that write a marked output, an
         * imported or host-visible resource, or nothing at all (unknown effects),
         * plus video/generic and kept-alive passes. Every resource a live pass
         * declares or binds keeps its writers alive, in any frame order, so
         * history read before it is written still counts. Culling is inactive
         * until at least one output is marked.
         * @param enabled False restores the previous behaviour (execute every alive pass).
         */
        auto SetPassCullingEnabled( bool enabled ) -> void;

        /** Marks a resource consumed outside the graph (displayed, read by the CPU or another system). */
        auto MarkOutput( FGTextureHandle handle ) -> void;
        auto MarkOutput( FGBufferHandle handle ) -> void;

        /** Never culls this pass, e.g. a debug view whose target is only inspected in captures. */
        auto SetPassKeepAlive( eastl::string_view passName, bool keepAlive ) -> void;

        /** Tags the queue a pass prefers (Daxa's uses_queue). Compute-tagged compute
         * passes move to the compute queue only while async compute is enabled. Video
         * passes always run on the video decode queue.
         */
        auto SetPassQueue( eastl::string_view passName, rhi::QueueType queue ) -> void;

        /** Runs compute-tagged passes on a separate compute queue, overlapping the
         * graphics passes that neither feed nor consume them. Needs a compute queue
         * distinct from the graphics queue; otherwise every pass stays on graphics.
         * Off by default; takes effect from the next Execute().
         */
        auto SetAsyncComputeEnabled( bool enabled ) -> void;

        /** Issues one barrier in front of a run of reads of a resource, covering every reader
         * in it, instead of one barrier per reader that adds a stage or an access.
         * On by default; takes effect from the next Execute().
         */
        auto SetReadBarrierMergingEnabled( bool enabled ) -> void;

        /** Records the barriers of consecutive passes that leave each other's resources alone
         * in one call in front of the first of them, instead of one call per pass.
         * On by default; takes effect from the next Execute().
         */
        auto SetBarrierGroupingEnabled( bool enabled ) -> void;

        /** Moves every pass to the earliest place its dependencies allow, so independent passes
         * sit next to each other and share barrier groups. Declared resource uses and explicit
         * dependencies are the only order the graph keeps: a pass relying on the recording order
         * in any other way has to declare it first. While async compute runs, the passes that may
         * leave for the compute queue keep their place, so their compute windows stay whole.
         * On by default; takes effect from the next Execute().
         */
        auto SetPassReorderingEnabled( bool enabled ) -> void;

        /** With reordering, groups each level's passes by workload ( draws, dispatches, copies ) and
         * moves lone passes of another kind to a level that holds their kind, so the graphics queue
         * switches between kinds less often. On by default; rebuilds the frame order.
         */
        auto SetWorkloadBatchingEnabled( bool enabled ) -> void;

        /** For testing: every pass records its own barrier for every use it declares. Nothing is
         * merged, grouped or skipped as already covered, whatever the switches above say.
         * Off by default; takes effect from the next Execute().
         */
        auto SetFineGrainedBarriersEnabled( bool enabled ) -> void;

        /** Registers a declarative task (Daxa's add_task); the only way to add a pass.
         * Declarations are static; use SetFrameResourceSetup / AddFrameResourceSetup
         * for per-frame refinement.
         * @param task Named task with at least an Executes callback.
         */
        auto AddTask( const FGTask &task, std::source_location source = std::source_location::current() ) -> void;

        /** Refreshes only concrete resource declarations before each Execute().
         * The callback must not allocate graph pipelines or record GPU commands.
         * Imports are retained through the graph submission and retired by fence.
         * A frame declaration overrides the static access for the same handle;
         * static dependency edges remain, including CPU preparation ordering.
         * This registers the initial setup; use AddFrameResourceSetup to extend it.
         *
         * @param passName Existing pass with no frame-resource setup registered yet.
         * @param setup Nonempty callback declaring this pass's per-frame resource uses.
         */
        auto SetFrameResourceSetup( eastl::string_view passName, FGFrameResourceSetup setup ) -> void;

        /** Appends per-frame declarations while preserving existing setup callbacks.
         * Callbacks run in registration order with one builder, so their resource
         * uses are combined before dependency ordering and barrier generation.
         * The same declaration-only restrictions as SetFrameResourceSetup apply.
         *
         * @param passName Existing pass whose per-frame declarations are extended.
         * @param setup Nonempty callback; it may be the first setup for the pass.
         */
        auto AddFrameResourceSetup( eastl::string_view passName, FGFrameResourceSetup setup ) -> void;

        auto DumpHierarchy() -> void;

        MKT_NODISCARD auto IsPassPresent( eastl::string_view passName ) const -> bool;
        MKT_NODISCARD auto IsPassCulled( eastl::string_view passName ) const -> bool;
        MKT_NODISCARD auto GetPassQueue( eastl::string_view passName ) const -> rhi::QueueType;
        MKT_NODISCARD auto IsAsyncComputeEnabled() const -> bool;
        MKT_NODISCARD auto IsReadBarrierMergingEnabled() const -> bool;
        MKT_NODISCARD auto IsBarrierGroupingEnabled() const -> bool;
        MKT_NODISCARD auto IsPassReorderingEnabled() const -> bool;
        MKT_NODISCARD auto IsWorkloadBatchingEnabled() const -> bool;
        MKT_NODISCARD auto IsFineGrainedBarriersEnabled() const -> bool;

        /** Whether passes address resources through the bindless table (Vulkan, D3D12).
         * Without it (D3D11, OpenGL) pipelines declare fixed slots and passes bind by slot:
         * ShaderContext::BindConstants, BindTexture, BindSampler and BindBuffer.
         */
        MKT_NODISCARD auto IsBindless() const -> bool;

        /** Passes recorded on the compute queue by the last Execute(), and the compute batches holding them. */
        MKT_NODISCARD auto GetAsyncComputePassCount() const -> core::u32;
        MKT_NODISCARD auto GetAsyncComputeWindowCount() const -> core::u32;

        /** Command-list submissions made by the last Execute(), over every queue. */
        MKT_NODISCARD auto GetBatchCount() const -> core::u32;
        MKT_NODISCARD auto GetCulledPassCount() const -> core::u32;

        MKT_NODISCARD auto GetNodeControl() const -> const FGNodeControl &;
        MKT_NODISCARD auto GetNodeControl() -> FGNodeControl &;
        MKT_NODISCARD auto GetStatisticsManager() const -> const FGStatisticsManager &;
        MKT_NODISCARD auto GetStatistics() const -> FrameGraphStatistics;
        MKT_NODISCARD auto GetGpuProfiler() -> GpuQueryProfiler &;

        MKT_NODISCARD auto GetTexture( FGTextureHandle handle ) const -> rhi::TextureHandle;
        MKT_NODISCARD auto GetBuffer( FGBufferHandle handle ) const -> rhi::BufferHandle;

        MKT_NODISCARD auto GetDescriptorTable() const -> rhi::DescriptorTableHandle;

        /** Descriptor releases require completion of every recording using the entry. */
        MKT_NODISCARD auto GetDescriptorAllocator() -> FrameGraphDescriptorAllocator &;
        MKT_NODISCARD auto GetDescriptorAllocator() const -> const FrameGraphDescriptorAllocator &;

        MKT_NODISCARD auto GetBlackboard() const -> const core::Blackboard &;

        MKT_NODISCARD auto ImportTexture( const filesystem::Path &path ) -> FGTextureHandle;
        MKT_NODISCARD auto ImportTexture( rhi::TextureHandle handle ) -> FGTextureHandle;
        MKT_NODISCARD auto ImportBuffer( rhi::BufferHandle handle ) -> FGBufferHandle;

        /** Imports world-owned backing through a source resolved before each Execute.
         * The handle and pass declarations remain stable across world changes and arena
         * growth. Descriptors retire by this graph's fence; access history stays shared.
         * Sources must not register graph work. An empty source result represents an
         * inactive feature; its passes must skip resource access until it becomes ready.
         *
         * @param name Label for graph diagnostics.
         * @param source Returns current backing and its creation metadata; storage is created lazily.
         * @return Graph-local handle whose backing is refreshed automatically.
         */
        MKT_NODISCARD auto ImportBuffer( eastl::string_view name, FGBufferImportSource source ) -> FGBufferHandle;

        /** Imports shared traversal data, including its retained BLAS cache.
         *
         * @param name Label for graph diagnostics.
         * @param source Returns current traversal storage; its build pass publishes the TLAS.
         * @return Graph-local handle refreshed before execution, without creating an AS.
         */
        MKT_NODISCARD auto ImportAccelerationStructure( eastl::string_view name,
            FGAccelerationImportSource source ) -> FGAccelerationStructureHandle;

        // TODO: Explore multilayered textures, this could be interesting for bloom which
        // due to resource usage limitations it implies multiple passes on same resources but different usages.
        // For instance within the same pass a resource can be used as render target but another mip maybe as shader read.
        // https://godotengine.org/article/rendering-acyclic-graph/
        /** Registers descriptions only; GPU objects are available after Compile(). */
        MKT_NODISCARD auto Create( const FGTextureDescription &desc ) -> FGTextureHandle;
        MKT_NODISCARD auto Create( const FGBufferDescription &desc ) -> FGBufferHandle;
        MKT_NODISCARD auto Create( const FGPipelineDescription &desc ) -> FGPipelineHandle;
        MKT_NODISCARD auto Create( const FGSamplerDescription &desc ) -> FGSamplerHandle;
        MKT_NODISCARD auto Create( const FGDenoiserDescription &desc ) -> FGDenoiserHandle;
        MKT_NODISCARD auto Create( const FGAccelerationStructureDescription &desc ) -> FGAccelerationStructureHandle;

        /** Registers a texture whose memory aliases other transients (Daxa's create_transient_image).
         * Its contents are undefined at its first use in every frame: that use must
         * fully overwrite it (clear, full-target draw or full dispatch). Storage is
         * placed before the first Execute() and may be replaced when the frame order
         * changes, so never cache its rhi::TextureHandle outside the graph.
         */
        MKT_NODISCARD auto CreateTransient( const FGTextureDescription &desc ) -> FGTextureHandle;

        /** Swaps the storage of two persistent textures after every frame in which
         * @p passName executed: a history ping-pong without a copy. The pass writes
         * @p first and reads @p second; next frame @p second holds what it wrote.
         */
        auto SwapTexturesAfterPass( eastl::string_view passName, FGTextureHandle first, FGTextureHandle second ) -> void;

        /** False gives every transient a dedicated allocation, to rule out aliasing bugs. */
        auto SetTransientAliasingEnabled( bool enabled ) -> void;
        MKT_NODISCARD auto GetTransientStatistics() const -> const FGTransientStatistics &;

        MKT_NODISCARD auto CreateShaderTable( FGPipelineHandle pipeline ) -> FGShaderTableHandle;

        /** Builds a variant of a graph pipeline on a worker thread: its stages compiled again with
         * @p macros added, e.g. the path tracer specialized for a scene ( vk_gltf_renderer's
         * "Optimize Shader" ). The graph keeps binding what it binds meanwhile, and waits for the
         * worker when it is destroyed. A failed build's future holds the exception.
         * https://github.com/nvpro-samples/vk_gltf_renderer/blob/main/docs/user-guide.md
         */
        MKT_NODISCARD auto BuildPipelineVariant( FGPipelineHandle pipeline, eastl::span<const shaders::ShaderMacro> macros )
            -> std::shared_future<rhi::PipelineHandle>;

        /** Binds @p variant ( built by BuildPipelineVariant ) wherever @p pipeline is bound, from the
         * next recorded frame, and rebuilds the pipeline's shader tables for it. An empty handle
         * binds the graph's own pipeline again. What it replaces retires once the GPU is done with
         * it. Between frames, on the render thread.
         */
        auto BindPipelineVariant( FGPipelineHandle pipeline, const rhi::PipelineHandle &variant ) -> void;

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

        auto RegisterReadback( FGReadbackTask::Callback &&execute, bool runEveryFrame = false ) -> void;

        MKT_NODISCARD static auto Create( renderer::rhi::IGpuDevice *device, ShaderLibrary *shaderLibrary ) -> eastl::unique_ptr<FrameGraph>;

    private:
        friend class FGCompiler;

        /** Creates (or replaces) the graph node behind a task. */
        auto AddDeclaredTextureUsage( const FGTaskUse &use ) -> void;
        auto CreatePassNode( eastl::string_view name, FGPassType type, FGTask::ExecuteCallback execute,
            std::source_location source ) -> FrameGraphPass &;

        // The compiler schedules these factories; creation stays with the graph.
        MKT_NODISCARD auto CreateResource( FGResourceType type, const FGNodeResource &node,
            rhi::PipelineHandle pipeline = {} ) -> core::Ref<core::Resource>;
        MKT_NODISCARD auto CreatePipeline( const FGPipelineDescription &description ) -> rhi::PipelineHandle;
        // Pipeline layout and vertex input of a fixed-slot pipeline (graphs without bindless tables).
        MKT_NODISCARD auto CreateExplicitLayout( const FGPipelineDescription &description ) -> rhi::PipelineLayoutHandle;
        MKT_NODISCARD auto CreateInputLayout( const FGPipelineDescription &description, const rhi::ShaderModuleHandle &vertex ) -> rhi::InputLayoutHandle;
        auto CreateBindlessTable() -> void;

        // Frame declarations (FrameGraphImports.cc): per-frame uses, frame order, culling.
        auto PrepareFrameResources() -> void;
        auto BuildFramePassOrder() -> void;
        auto OrderPassesByLevel() -> void;
        auto RefreshFramePasses() -> void;
        auto CullUnusedPasses() -> void;
        auto RetireFrameImports() -> void;
        MKT_NODISCARD auto GetUndeclaredUseCount() const -> core::usize;

        // Planning: what the batch planner sees of each frame-order pass.
        MKT_NODISCARD auto GetPlanPasses() const -> eastl::vector<FGPlanPass>;
        MKT_NODISCARD auto IsPassExecutable( const FrameGraphPass &pass ) const -> bool;

        // Async compute is enabled and the device has a compute queue apart from graphics.
        MKT_NODISCARD auto IsAsyncComputeActive() const -> bool;

        // Barriers: groups the passes whose barriers are recorded together, and gives each
        // read the scope of the run of reads it starts or continues.
        auto PlanBarrierGroups() -> void;
        auto PlanReadGroups() -> void;

        // The access history every use of a resource goes through; views resolve to their storage.
        MKT_NODISCARD auto GetAccessHistory( FGResourceHandle handle ) const -> const FGBarrierHistory *;

        // Transients: placed for the current frame order and schedule; their access
        // history restarts every frame.
        auto UpdateTransientResources() -> void;
        auto ResetTransientHistories() -> void;

        // Recording (FrameGraphExecution.cc): graphics records the frame order; other
        // batches take their resources at their start and return them at their end.
        auto RecordBatches() -> void;
        /** Records one pass; returns the kind of work it recorded ( FGWorkload ). */
        auto RecordPass( core::u32 index, const FGBatch &batch, bool profile ) -> FGWorkload;
        auto EnterBatch( FGBatch &batch, rhi::ICommandList &graphics ) -> void;
        auto LeaveBatch( FGBatch &batch, rhi::ICommandList &graphics ) -> void;
        auto BindResources( rhi::ICommandList &commands ) -> void;
        auto SubmitResourceBarriers( core::u32 index, rhi::ICommandList &commands ) -> void;
        MKT_NODISCARD auto GetFirstBatchUse( const FGBatch &batch, FGResourceHandle handle ) const -> FGBarrierHistory;

        // After recording: submission, history swaps and fence-based retirement.
        auto SubmitBatches() -> void;
        auto ApplyTextureSwaps() -> void;
        auto CollectRetiredResources() -> void;
        auto ProcessReadbackTasks( core::u64 submissionFenceValue ) -> void;

    private:
        struct ReadbackTask {
            core::u32 mTaskID{};
            FGReadbackTask::Callback mTask{};

            bool mRunsPerFrame{};
            bool mHasBeenRegistered{};
        };

        struct RetiredResource {
            core::Ref<core::Resource> mResource{};
            core::u64 mFenceValue{};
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
        rhi::IGpuDevice *mDevice{};
        ShaderLibrary *mShaderLibrary{};

        core::Blackboard mBlackboard{};

        // Execution plan
        core::Ref<FGExecutionPlan> mExecutionPlan{};
        eastl::unique_ptr<FGNodeControl> mNodeControl{};

        // Management
        eastl::unique_ptr<FGScheduler> mScheduler{};
        eastl::unique_ptr<FGTaskRecorder> mRecorder{};
        eastl::unique_ptr<FGCompiler> mGraphCompiler{};
        eastl::unique_ptr<FGResourceManager> mResourceManager{};
        eastl::unique_ptr<FrameGraphDescriptorAllocator> mDescriptorAllocator{};
        eastl::unique_ptr<FGReadbackManager> mReadbackManager{};
        eastl::unique_ptr<FGTransientAllocator> mTransients{};
        eastl::vector<FGResourceHandle> mTransientHandles{};

        rhi::PipelineLayoutHandle mPipelineLayout{};// The bindless layout; empty without bindless tables.
        bool mBindless{};

        // Statistics
        core::u32 mExecutedPassCount{};
        core::u32 mWorkloadSwitchCount{};
        bool mRecordedThisFrame{};

        eastl::unique_ptr<GpuQueryProfiler> mGpuProfiler{};
        eastl::unique_ptr<FGStatisticsManager> mStatisticsManager{};

        eastl::vector<ReadbackTask> mReadbackTasks{};
        eastl::vector<eastl::string> mFramePassOrder{};
        bool mHasFrameResourceSetup{};
        bool mFrameOrderDirty{ true };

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
        bool mPassReorderingEnabled{ true };
        bool mWorkloadBatchingEnabled{ true };

        // Dead-pass culling state.
        bool mPassCullingEnabled{};
        core::u32 mCulledPassCount{};
        core::usize mUndeclaredUseCount{};

        eastl::vector<RetiredResource> mRetiredResources{};
        eastl::vector<TextureSwap> mTextureSwaps{};

        // Completion of every batch of a submitted frame.
        core::u64 mFenceValue{};
        rhi::FenceHandle mFence{};

        // This frame's batches, rebuilt every Execute() from the frame order.
        bool mAsyncComputeEnabled{};
        FGSchedule mSchedule{};

        // Read groups still open while PlanReadGroups walks the frame, by access history.
        bool mReadBarrierMergingEnabled{ true };
        ankerl::unordered_dense::map<const FGBarrierHistory *, FGBarrierHistory> mOpenReadGroups{};

        // This frame's barrier groups by frame pass, and the uses of the group being built by access history.
        bool mBarrierGroupingEnabled{ true };
        bool mFineGrainedBarriers{};
        eastl::vector<BarrierGroup> mBarrierGroups{};
        ankerl::unordered_dense::map<const FGBarrierHistory *, FGBarrierHistory> mBarrierGroupUses{};

        // Pipeline variants: the graph's own pipeline behind each swapped one, and the builds the
        // destructor waits for.
        ankerl::unordered_dense::map<FGResourceHandle, rhi::PipelineHandle> mBasePipelines{};
        eastl::vector<std::shared_future<rhi::PipelineHandle>> mPipelineBuilds{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_HH
