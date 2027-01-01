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

#ifndef MIKOTO_FRAME_GRAPH_FRAME_GRAPH_HH
#define MIKOTO_FRAME_GRAPH_FRAME_GRAPH_HH

#include <mutex>
#include <source_location>

#include <ankerl/unordered_dense.h>

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/FGCompiler.hh>
#include <FrameGraph/FGDescriptions.hh>
#include <FrameGraph/FGPlanner.hh>
#include <FrameGraph/FGResources.hh>
#include <FrameGraph/FGTask.hh>
#include <FrameGraph/FGTaskRecorder.hh>
#include <FrameGraph/FGTypes.hh>
#include <FrameGraph/GpuProfiler.hh>

#include <Rhi/CommandList.hh>
#include <Rhi/GpuDevice.hh>
#include <Rhi/Texture.hh>
#include <Rhi/Types.hh>

namespace mikoto::graphics {

    // =================================================
    // What tools see of a graph
    // =================================================

    class FrameGraph;

    /** Why a pass is part of a frame, or isn't. */
    enum class FGPassState : core::u8 {
        eRan,
        eIdle,     /**< It had no work ( FGTask::RunsWhen ). */
        eUnused,   /**< Nothing reads what it writes. */
        eDisabled,
    };

    /** A resource from one write to the next. Every write makes another one. */
    struct FGSnapshotResource {
        static constexpr core::u32 kNone{ ~core::u32{} };

        eastl::string mName{};
        FGResourceHandle mHandle{}; /**< The same for all that share their storage, one write after another. */
        FGResourceType mType{ FGResourceType::eInvalid };

        core::uint3 mSize{}; /**< Of a texture; the depth also counts layers. */
        core::u32 mMipCount{};
        rhi::Format mFormat{ rhi::Format::eUnknown };
        core::u64 mBytes{};

        // By the places of passes and resources in the snapshot.
        core::u32 mWriter{ kNone };   /**< None for contents from outside, or from the frame before. */
        core::u32 mPrevious{ kNone }; /**< What was in the same storage before this write. */
        eastl::vector<core::u32> mReaders{};

        bool mIsOutput{};   /**< It leaves the graph. */
        bool mIsImported{};
        bool mIsTransient{};

        // Where a transient one lies in the memory that they share, and during which passes.
        core::u32 mBlock{ kNone };
        core::u64 mOffset{};
        core::u32 mFirstPass{};
        core::u32 mLastPass{};
    };

    /** A shader of a pass. */
    struct FGSnapshotShader {
        filesystem::Path mPath{};
        FGStageType mStage{ FGStageType::eCount };
        eastl::string mEntryPoint{};
    };

    /** A pass, and what it reads and writes as places in FrameGraphSnapshot::mResources. */
    struct FGSnapshotPass {
        eastl::string mName{};
        eastl::string mGroup{};
        FGPassType mType{ FGPassType::eGeneric };
        FGPassState mState{ FGPassState::eRan };
        FGExecutionPolicy mPolicy{ FGExecutionPolicy::ePerFrame };
        rhi::QueueType mQueue{ rhi::QueueType::eGraphics }; /**< Where it ran, not where it may. */

        core::uint2 mOutputSize{};
        eastl::vector<core::u32> mReads{};
        eastl::vector<core::u32> mWrites{};

        // Where each of them is used: a bit for every FGPipelineStage.
        eastl::vector<core::u32> mReadStages{};
        eastl::vector<core::u32> mWriteStages{};

        // The code that declares it, where the engine was built, and what it ran the last time.
        core::cstr mFile{};
        core::u32 mLine{};
        eastl::vector<FGSnapshotShader> mShaders{};
    };

    /** A frame of a graph as plain values, which stay when the graph changes. Its passes are in the order they ran in. */
    struct FrameGraphSnapshot {
        eastl::vector<FGSnapshotPass> mPasses{};
        eastl::vector<FGSnapshotResource> mResources{};

        // Memory of the transient textures: what they need, and what they take because they share it.
        core::u64 mRequestedBytes{};
        core::u64 mCommittedBytes{};
        core::u64 mKeptBytes{}; /**< Of the graph's other textures and buffers, which stay from frame to frame. */
        eastl::vector<core::u64> mBlockSizes{};
    };

    /** Looks at textures right after a pass wrote them: later ones may use the same memory for something else. */
    class IFrameGraphObserver {
    public:
        virtual ~IFrameGraphObserver() = default;

        /** Whether to show what @p pass wrote into @p texture, which is FGSnapshotResource::mHandle. */
        MKT_NODISCARD virtual auto Wants( eastl::string_view pass, FGResourceHandle texture ) const -> bool = 0;

        /**
         * Records into the frame, on the graphics queue and outside of any pass. Compute shaders can read the texture
         * until this returns.
         */
        virtual auto OnWritten( rhi::ICommandList *commands, eastl::string_view pass, FGResourceHandle texture, const rhi::TextureHandle &image ) -> void = 0;
    };

    /** Every graph there is. Graphs enter and leave by themselves, on any thread. */
    class FrameGraphList final : public core::INonCopyable {
    public:
        auto Add( const FrameGraph &graph ) -> void;
        auto Remove( const FrameGraph &graph ) -> void;

        /** For each graph that drew at least once. None can go away until this returns. */
        auto ForEach( const eastl::function<void( const FrameGraph & )> &visit ) const -> void;

        /** One graph at a time is looked at, from its next frame on; null for none. The observer has to stop before it goes. */
        auto Observe( const FrameGraph *graph, IFrameGraphObserver *observer ) -> void;

        MKT_NODISCARD auto GetObserver( const FrameGraph &graph ) const -> IFrameGraphObserver *;

    private:
        mutable std::mutex mMutex{};
        eastl::vector<const FrameGraph *> mGraphs{};

        const FrameGraph *mObserved{}; /**< Only to compare with: it may be gone already. */
        IFrameGraphObserver *mObserver{};
    };

    // =================================================
    // The graph
    // =================================================
    class ComputeContext;
    class GeneralContext;
    class PassContext;
    class RasterContext;
    class RayTracingContext;
    class ShaderContext;
    class ShaderLibrary;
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

        /** Memory that textures of a frame share. */
        FGTransientStatistics mTransients{};
    };

    /** Gets data that arrived from the GPU Device. */
    using FGReadbackCallback = eastl::function<void( core::Blackboard &, const FGResources & )>;

    /** Calls back once the GPU Device finished the frame that copied the data. */
    class FGReadbacks final {
    public:
        auto Add( FGReadbackCallback callback, bool runsEveryFrame ) -> void;

        /** Those that wait for nothing yet now wait for this frame. */
        auto WaitFor( core::u64 frame ) -> void;

        /** Calls those whose frame is done. */
        auto Run( core::u64 completedFrame, core::Blackboard &blackboard, const FGResources &resources ) -> void;

    private:
        // [Internal types]
        struct Readback {
            FGReadbackCallback mCallback{};
            core::u64 mFrame{}; /**< Zero while it waits for none. */
            bool mRunsEveryFrame{};
        };

    private:
        eastl::vector<Readback> mReadbacks{};
    };

    using FGResourcePreparationCallback = eastl::function<void( FGResourcePreparationContext &, core::Blackboard & )>;

    /** What a graph gets from its program. RenderSystem::CreateFrameGraph fills it in. */
    struct FrameGraphCreateInfo {
        rhi::IGpuDevice *mDevice{};
        ShaderLibrary *mShaderLibrary{};
        FrameGraphFlags mFlags{};

        FrameGraphList *mGraphs{}; /**< It enters itself there, and finds who looks at it. May be null. */
        FGSubmitCallback mSubmit{};
    };

    /**
     * The passes of a frame and the resources between them. It orders the passes, places barriers, shares memory
     * between resources that don't live at the same time, and spreads work over the queues.
     */
    class FrameGraph final {
    public:
        explicit FrameGraph( const FrameGraphCreateInfo &info );

        // =================================================
        // Building: what there is
        // =================================================

        MKT_NODISCARD auto Create( const FGBufferDescription &description ) -> FGBufferHandle;
        MKT_NODISCARD auto Create( const FGTextureDescription &description ) -> FGTextureHandle;
        MKT_NODISCARD auto Create( const FGSamplerDescription &description ) -> FGSamplerHandle;
        MKT_NODISCARD auto Create( const FGPipelineDescription &description ) -> FGPipelineHandle;
        MKT_NODISCARD auto Create( const FGDenoiserDescription &description ) -> FGDenoiserHandle;
        MKT_NODISCARD auto Create( const FGAccelerationStructureDescription &description ) -> FGAccelerationStructureHandle;
        MKT_NODISCARD auto CreateShaderTable( FGPipelineHandle pipeline ) -> FGShaderTableHandle;

        /** Makes a compute pipeline of one shader. */
        MKT_NODISCARD auto CreateCompute( eastl::string_view name, const filesystem::Path &shader ) -> FGPipelineHandle;

        /** Makes a texture that only lives within a frame. Its memory is shared with others of that kind. */
        MKT_NODISCARD auto CreateTransient( const FGTextureDescription &description ) -> FGTextureHandle;

        /** Makes a texture that is either kept from frame to frame, or only lives within one ( CreateTransient ). */
        MKT_NODISCARD auto Create( const FGTextureDescription &description, bool isKept ) -> FGTextureHandle;

        /** Makes a texture from a picture file. */
        MKT_NODISCARD auto LoadTexture( const filesystem::Path &path ) -> FGTextureHandle;

        /** Brings a buffer that others own into the graph; no handle for none. */
        MKT_NODISCARD auto ImportBuffer( const rhi::BufferHandle &buffer ) -> FGBufferHandle;

        /**
         * Brings a texture that others own into the graph; no handle for none.
         * @param initialUsage What its owner left it in. A texture with contents needs it, or they are lost.
         */
        MKT_NODISCARD auto ImportTexture( const rhi::TextureHandle &texture, const rhi::ResourceUsage &initialUsage = {} ) -> FGTextureHandle;

        // What is another one each frame, or not always there: the graph asks the source at the start of each frame. The
        // sources of lists are asked in the order of these calls, after the two others.
        MKT_NODISCARD auto ImportBuffer( eastl::string_view name, FGBufferImportSource source ) -> FGBufferHandle;
        MKT_NODISCARD auto ImportAccelerationStructure( eastl::string_view name, FGAccelerationImportSource source ) -> FGAccelerationStructureHandle;
        MKT_NODISCARD auto ImportTextures( eastl::string_view name, FGTextureListSource source ) -> FGTextureListHandle;
        MKT_NODISCARD auto ImportBuffers( eastl::string_view name, FGBufferListSource source ) -> FGBufferListHandle;

        // =================================================
        // Building: what happens
        // =================================================

        /** Throws when there is a pass of that name already. */
        auto AddTask( const FGTask &task, std::source_location source = std::source_location::current() ) -> void;

        /** One more use for a pass that somebody else added: shaders that find the textures by number. */
        auto AddRead( eastl::string_view pass, FGPipelineStage stage, FGTextureListHandle textures ) -> void;

        auto RegisterReadback( FGReadbackCallback callback, bool runsEveryFrame = false ) -> void;

        /** Exchanges two textures after each frame in which the pass ran, so that one becomes the other's history. */
        auto SwapTexturesAfterPass( eastl::string_view pass, FGTextureHandle first, FGTextureHandle second ) -> void;

        /** Keeps the passes that lead to this resource. Without an output nothing is culled. */
        auto MarkOutput( FGBufferHandle buffer ) -> void;
        auto MarkOutput( FGTextureHandle texture ) -> void;

        /** Orders the passes and makes the GPU's objects. Needed after passes were added. */
        auto Compile() -> void;

        // =================================================
        // Each frame
        // =================================================

        /**
         * Resolves imports and cooks CPU data before rendering, without GPU commands.
         * Buffer replacements retain the graph's normal retirement and access history.
         * @param prepare Callback for CPU extraction and resource sizing. Uploads and
         * compute work must remain in passes executed by Execute().
         */
        auto PrepareResources( const FGResourcePreparationCallback &prepare ) -> void;

        /**
         * Plans, records and submits a frame.
         * @param frame The program's number for it ( GetLastFrame ).
         */
        auto Execute( core::u64 frame ) -> void;

        /** Calls back with data that arrived from the GPU Device. */
        auto ExecuteReadbacks() -> void;

        // =================================================
        // While it runs, without compiling anew
        // =================================================

        /** Also wakes a pass that waits for it ( FGTask::RunsWhenWoken ). */
        auto EnablePass( eastl::string_view pass ) -> void;

        /** The pass is skipped until it is enabled again. */
        auto DisablePass( eastl::string_view pass ) -> void;

        auto SetPassQueue( eastl::string_view pass, rhi::QueueType queue ) -> void;
        auto SetOptimizations( FGOptimizations optimizations ) -> void;

        /** Has the graph's work timed, as one view of the profiler. Without it nothing is. */
        auto SetGpuProfiler( GpuProfiler &profiler, core::u32 view ) -> void;

        // =================================================
        // Questions
        // =================================================

        /** Calls @p visit with each pass, in the order they were added. */
        auto ForEachPass( const eastl::function<void( const FGPass & )> &visit ) const -> void;

        /** Shaders find resources by number. Otherwise passes bind them by slot. */
        MKT_NODISCARD auto IsBindless() const -> bool;

        /** What modules ask before they register something that only debug outputs need. */
        MKT_NODISCARD auto GetFlags() const -> FrameGraphFlags;
        MKT_NODISCARD auto GetOptimizations() const -> FGOptimizations;

        MKT_NODISCARD auto IsPassPresent( eastl::string_view pass ) const -> bool;

        /** Null when there is none. */
        MKT_NODISCARD auto FindPass( eastl::string_view pass ) const -> const FGPass *;

        MKT_NODISCARD auto GetBuffer( FGBufferHandle buffer ) const -> rhi::BufferHandle;
        MKT_NODISCARD auto GetTexture( FGTextureHandle texture ) const -> rhi::TextureHandle;

        // =================================================
        // For panels and tools
        // =================================================

        /** Whether there is a last frame to show. */
        MKT_NODISCARD auto HasRun() const -> bool;

        /** The number that Execute got last. */
        MKT_NODISCARD auto GetLastFrame() const -> core::u64;

        /** Another value whenever a snapshot would look different, apart from times. */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

        /** The graph's view in GPU profiles ( GpuView::mID ). */
        MKT_NODISCARD auto GetGpuView() const -> core::u32;
        MKT_NODISCARD auto GetGpuProfiler() const -> GpuProfiler *;
        MKT_NODISCARD auto GetStatistics() const -> FrameGraphStatistics;

        /**
         * The last frame as plain values, for whoever shows the graph.
         * @param recentPasses Without work they are described as if they had run.
         */
        MKT_NODISCARD auto MakeSnapshot( const ankerl::unordered_dense::set<eastl::string> &recentPasses = {} ) const -> FrameGraphSnapshot;

        // =================================================
        // Data that modules leave for each other
        // =================================================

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

        /** Data registered by an earlier module, or null. */
        template<typename T>
        MKT_NODISCARD auto TryGetData() const -> const T * {
            MKT_BEGIN_PROFILER();
            return mBlackboard.TryGet<T>();
        }

        template<typename T>
        MKT_NODISCARD auto Exists() const -> bool {
            MKT_BEGIN_PROFILER();
            return mBlackboard.Contains<T>();
        }

        /** All of it, for helpers that resolve their own inputs. */
        MKT_NODISCARD auto GetBlackboard() -> core::Blackboard &;
        MKT_NODISCARD auto GetBlackboard() const -> const core::Blackboard &;

        ~FrameGraph();

    private:
        // [Internal types]
        struct TextureSwap {
            eastl::string mPass{};
            FGTextureHandle mFirst{};
            FGTextureHandle mSecond{};
        };

    private:
        // [Internal usage]

        /** Textures that the graph makes get every usage their passes declare, so a description cannot miss one. */
        auto AddDeclaredTextureUsage( const FGTaskUse &use ) -> void;

        /** Asks for the textures and buffers of this frame, and notes their uses. Returns whether these are others than in the last one. */
        MKT_NODISCARD auto RefreshFrameUses() -> bool;

        /** Asks the passes whether they have work ( FGTask::RunsWhen ). */
        auto FindIdlePasses() -> void;

        auto SwapTextures() -> void;
        auto ReleaseUnusedImports() -> void;

        /** What applies in this frame: nothing runs beside a pass that is measured alone, or on a queue the device doesn't have. */
        MKT_NODISCARD auto GetFrameOptimizations() const -> FGOptimizations;
        MKT_NODISCARD auto GetUndeclaredUseCount() const -> core::usize;

        /** The shaders of the pipelines that a pass bound, each once. */
        MKT_NODISCARD auto ListShaders( const FGPass &pass ) const -> eastl::vector<FGSnapshotShader>;

    private:
        rhi::IGpuDevice *mDevice{};
        ShaderLibrary *mShaderLibrary{};
        FrameGraphList *mGraphs{};
        FrameGraphFlags mFlags{};
        FGOptimizations mOptimizations{ FGOptimizationBits::Default };

        // What was declared.
        core::Blackboard mBlackboard{};
        FGPassList mPasses{};
        FGResources mResources;
        FGReadbacks mReadbacks{};
        eastl::vector<TextureSwap> mTextureSwaps{};

        // What is made of it, and for which optimizations.
        FGCompiler mCompiler;
        FGExecutionPlan mExecutionPlan{};
        FGOptimizations mCompiledFor{};
        bool mNeedsPlan{ true }; /**< Passes, outputs or queues have changed. */

        // What a frame does with it.
        FGPlanner mPlanner{};
        FGFramePlan mFramePlan{}; /**< of the last frame */
        FGTaskRecorder mRecorder;

        // For whoever looks at it.
        FrameGraphStatistics mStatistics{};
        GpuProfiler *mGpuProfiler{};
        core::u32 mGpuView{};
        core::u64 mLastFrame{};
    };
}// namespace mikoto::graphics

#endif// MIKOTO_FRAME_GRAPH_FRAME_GRAPH_HH
