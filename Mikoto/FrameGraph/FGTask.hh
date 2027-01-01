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

#ifndef MIKOTO_FRAME_GRAPH_FG_TASK_HH
#define MIKOTO_FRAME_GRAPH_FG_TASK_HH

#include <source_location>
#include <tuple>
#include <type_traits>

#include <ankerl/unordered_dense.h>

#include <EASTL/fixed_vector.h>
#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FGResources.hh>
#include <FrameGraph/FGTypes.hh>

#include <Rhi/CommandList.hh>
#include <Rhi/Types.hh>

namespace mikoto::graphics {

    class FGPassRecording;

    // =================================================
    // What a module declares
    // =================================================

    /** @cond */
    /** Argument list of a callable's call operator (lambdas and function objects). */
    template<typename Callable>
    struct FGCallableTraits : FGCallableTraits<decltype( &Callable::operator() )> {};

    template<typename Class, typename Result, typename... Arguments>
    struct FGCallableTraits<Result ( Class::* )( Arguments... ) const> {
        using ArgumentList = std::tuple<Arguments...>;
    };

    template<typename Class, typename Result, typename... Arguments>
    struct FGCallableTraits<Result ( Class::* )( Arguments... )> {
        using ArgumentList = std::tuple<Arguments...>;
    };
    /** @endcond */

    /** The context type a task callback takes as its first parameter. */
    template<typename Callback>
    using FGCallbackContext = std::remove_cvref_t<std::tuple_element_t<0, typename FGCallableTraits<std::decay_t<Callback>>::ArgumentList>>;

    /** One resource access declared by a task. */
    struct FGTaskUse {
        FGResourceHandle mHandle{}; /**< Of a resource, or of a list ( mIsList ). */
        FGResourceType mType{ FGResourceType::eTexture };
        FGPipelineStage mStage{ FGPipelineStage::eUnknown };
        FGResourceAccess mAccess{ FGResourceAccess::eNone };
        bool mSwitches{}; /**< A raster target the task also reads while recording ( SwitchableTarget ). */
        bool mIsList{};   /**< What a source brings in each frame ( FrameGraph::ImportTextures ). */
    };

    /** Declares a pass: what it reads and writes, how it runs, and the function that records it. */
    class FGTask final {
    public:
        using ExecuteCallback = eastl::function<void( FGPassRecording &, core::Blackboard & )>;
        using WorkCondition = eastl::function<bool()>;

        static constexpr core::u32 kMaxUses{ 32 };

        /** Shader-read (sampled) access. */
        auto Reads( FGTextureHandle texture ) -> FGTask &;
        auto Reads( FGBufferHandle buffer ) -> FGTask &;
        auto Reads( FGPipelineStage stage, FGTextureHandle texture ) -> FGTask &;
        auto Reads( FGPipelineStage stage, FGBufferHandle buffer ) -> FGTask &;

        /** A sampled texture read. */
        auto Samples( FGTextureHandle texture ) -> FGTask &;
        auto Samples( FGPipelineStage stage, FGTextureHandle texture ) -> FGTask &;

        /** Read-only storage-image access (general layout). */
        auto ReadsStorage( FGTextureHandle texture ) -> FGTask &;
        auto ReadsStorage( FGPipelineStage stage, FGTextureHandle texture ) -> FGTask &;
        auto ReadsStorage( FGPipelineStage stage, FGBufferHandle buffer ) -> FGTask &;

        /** Shader-write (storage) access. Orders after every earlier reader and writer. */
        auto Writes( FGTextureHandle texture ) -> FGTask &;
        auto Writes( FGBufferHandle buffer ) -> FGTask &;
        auto Writes( FGPipelineStage stage, FGTextureHandle texture ) -> FGTask &;
        auto Writes( FGPipelineStage stage, FGBufferHandle buffer ) -> FGTask &;

        /** A write that may overlap neighbouring concurrent writes in any order: atomic
         * accumulation or disjoint regions ( FGResourceAccess::eWriteConcurrent ). Consecutive
         * concurrent writers depend only on what came before the run and share one barrier;
         * later readers and writers wait for the whole run. */
        auto WritesConcurrent( FGPipelineStage stage, FGTextureHandle texture ) -> FGTask &;
        auto WritesConcurrent( FGPipelineStage stage, FGBufferHandle buffer ) -> FGTask &;

        /** Read-modify-write; the graph treats it as a write that keeps earlier contents. */
        auto ReadsWrites( FGTextureHandle texture ) -> FGTask &;
        auto ReadsWrites( FGBufferHandle buffer ) -> FGTask &;

        auto IndexBuffer( FGBufferHandle buffer ) -> FGTask &;
        auto VertexBuffer( FGBufferHandle buffer ) -> FGTask &;
        auto ColorAttachment( FGTextureHandle texture ) -> FGTask &;

        /** A buffer that draws or dispatches take their arguments from. */
        auto IndirectArguments( FGBufferHandle buffer ) -> FGTask &;

        /** A colour target the task draws into, then samples or copies, as often as it likes while it
         * records: layers that are filtered and composited, masks. RasterContext places the barriers
         * between those uses; to every other pass it is a plain colour attachment. */
        auto SwitchableTarget( FGTextureHandle texture ) -> FGTask &;

        auto DepthAttachment( FGTextureHandle texture, FGResourceAccess access = FGResourceAccess::eWrite ) -> FGTask &;

        /** Ray queries / trace rays against an acceleration structure. */
        auto Reads( FGPipelineStage stage, FGAccelerationStructureHandle structure ) -> FGTask &;

        /** Builds or refits an acceleration structure. */
        auto Builds( FGAccelerationStructureHandle structure ) -> FGTask &;

        /** Explicit stage and access, for accesses chosen at run time
         * (e.g. a depth target that is written only with MSAA). */
        auto Uses( FGPipelineStage stage, FGTextureHandle texture, FGResourceAccess access ) -> FGTask &;
        auto Uses( FGPipelineStage stage, FGBufferHandle buffer, FGResourceAccess access ) -> FGTask &;
        auto Uses( FGPipelineStage stage, FGAccelerationStructureHandle structure, FGResourceAccess access ) -> FGTask &;
        auto Uses( FGPipelineStage stage, FGDenoiserHandle denoiser, FGResourceAccess access ) -> FGTask &;

        auto CopySource( FGBufferHandle buffer ) -> FGTask &;
        auto CopySource( FGTextureHandle texture ) -> FGTask &;
        auto CopyDestination( FGBufferHandle buffer ) -> FGTask &;
        auto CopyDestination( FGTextureHandle texture ) -> FGTask &;

        // The same for whatever a source brings in each frame: none, one or many. Callbacks get their handles from PassContext::Find.

        auto Reads( FGTextureListHandle textures ) -> FGTask &;
        auto Reads( FGPipelineStage stage, FGTextureListHandle textures ) -> FGTask &;
        auto Writes( FGTextureListHandle textures ) -> FGTask &;
        auto ColorAttachment( FGTextureListHandle textures ) -> FGTask &;
        auto CopySource( FGTextureListHandle textures ) -> FGTask &;
        auto CopyDestination( FGTextureListHandle textures ) -> FGTask &;
        auto Uses( FGPipelineStage stage, FGTextureListHandle textures, FGResourceAccess access ) -> FGTask &;
        auto Uses( FGPipelineStage stage, FGBufferListHandle buffers, FGResourceAccess access ) -> FGTask &;

        /** Never culled, e.g. a debug view only inspected in captures. */
        auto KeepAlive( bool keepAlive = true ) -> FGTask &;

        /** Leaves the task out of every frame in which it has nothing to do: no barriers, labels or
         * timestamps are recorded for it. The graph asks once per frame, before it plans the frame and
         * before any task records, so the answer cannot depend on what another task of the same frame
         * finds out. A task that clears or initializes something others read has work even with
         * nothing to draw. */
        auto RunsWhen( WorkCondition condition ) -> FGTask &;

        /** Runs in one frame and never again: tables that are made once, or a device that has to be started. */
        auto RunsOnce() -> FGTask &;

        /** Runs in one frame, and then in the next one after each FrameGraph::EnablePass: results that
         * are kept until what they were made from changes. */
        auto RunsWhenWoken() -> FGTask &;

        /** Sets the work recorded when the task executes. The callback takes the context of
         * the task's kind (see the file comment) and optionally the graph's blackboard.
         */
        template<typename Callback>
        auto Executes( Callback callback ) -> FGTask & {
            using Context = FGCallbackContext<Callback>;

            RequirePassType( Context::kPassType );

            mCallback = [callback = eastl::move( callback )]
            ( FGPassRecording &recording, core::Blackboard &blackboard ) mutable {
                Context context{ recording };

                if constexpr ( std::is_invocable_v<Callback &, Context &, core::Blackboard &> ) {
                    callback( context, blackboard );
                }
                else {
                    callback( context );
                }
            };

            return *this;
        }

        MKT_NODISCARD auto IsKeptAlive() const -> bool;
        MKT_NODISCARD auto GetPassType() const -> FGPassType;
        MKT_NODISCARD auto GetName() const -> eastl::string_view;
        MKT_NODISCARD auto GetGroup() const -> eastl::string_view;
        MKT_NODISCARD auto GetCallback() const -> const ExecuteCallback &;
        MKT_NODISCARD auto GetWorkCondition() const -> const WorkCondition &;
        MKT_NODISCARD auto GetExecutionPolicy() const -> FGExecutionPolicy;
        MKT_NODISCARD auto GetUses() const -> const eastl::fixed_vector<FGTaskUse, kMaxUses> &;

        // A group is what the pass is part of, such as "Shadows": profiles and the frame graph's panel show its passes as
        // one step. Without one the pass stands for itself.

        /** A pass that decodes pictures, on the decode queue. */
        MKT_NODISCARD static auto VideoDecode( eastl::string_view name, eastl::string_view group = {} ) -> FGTask;

        /** A pass that encodes pictures, on the encode queue. */
        MKT_NODISCARD static auto VideoEncode( eastl::string_view name, eastl::string_view group = {} ) -> FGTask;

        /** A pass that draws, on the graphics queue. */
        MKT_NODISCARD static auto Raster( eastl::string_view name, eastl::string_view group = {} ) -> FGTask;

        /** A pass that only dispatches, so it may run on the compute queue. */
        MKT_NODISCARD static auto Compute( eastl::string_view name, eastl::string_view group = {} ) -> FGTask;

        /** A pass that may draw and dispatch. */
        MKT_NODISCARD static auto General( eastl::string_view name, eastl::string_view group = {} ) -> FGTask;

        /** A pass that only copies. */
        MKT_NODISCARD static auto Transfer( eastl::string_view name, eastl::string_view group = {} ) -> FGTask;

        /** A pass that traces rays. */
        MKT_NODISCARD static auto RayTracing( eastl::string_view name, eastl::string_view group = {} ) -> FGTask;

    private:
        // [Internal usage]
        FGTask( eastl::string_view name, eastl::string_view group, FGPassType type, FGPipelineStage defaultStage );

        // Throws when a callback's context does not belong to this task's kind.
        auto RequirePassType( FGPassType contextType ) const -> void;
        auto Use( FGResourceHandle handle, FGResourceType type, FGPipelineStage stage, FGResourceAccess access, bool isList = false ) -> FGTask &;

    private:
        eastl::string mName{};
        eastl::string mGroup{};
        FGPassType mPassType{ FGPassType::eGraphics };
        FGPipelineStage mDefaultStage{ FGPipelineStage::ePixelShader };

        ExecuteCallback mCallback{};
        WorkCondition mRunsWhen{};
        FGExecutionPolicy mExecutionPolicy{ FGExecutionPolicy::ePerFrame };
        eastl::fixed_vector<FGTaskUse, kMaxUses> mUses{};

        bool mKeepAlive{};
    };

    // =================================================
    // What the graph keeps
    // =================================================

    /** A pass by its place among those that were added. */
    using FGPassIndex = core::u32;

    /** A pass's last frame, and its times since the graph was made. */
    struct FGPassStatistics {
        rhi::CommandListStatistics mCommands{};

        // Milliseconds that the processor spends in the pass's callback.
        core::u64 mExecutionCount{};
        core::f64 mMaxExecutionTime{};
        core::f64 mMinExecutionTime{};
        core::f64 mLastExecutionTime{};
    };

    /** A use of whatever a source brings in a frame ( FGTextureListHandle, FGBufferListHandle ). */
    struct FGListUse {
        core::u32 mList{};
        FGResourceType mType{ FGResourceType::eTexture };
        FGPipelineStage mStage{ FGPipelineStage::eUnknown };
        FGResourceAccess mAccess{ FGResourceAccess::eNone };
    };

    /** A pass as the graph stores it. */
    struct FGPass {
        static constexpr core::u32 kMaxResources{ 32 };

        eastl::string mName{};
        eastl::string mGroup{}; /**< What it is part of ( FGTask::Raster ). */
        eastl::string mDebugLabel{};
        std::source_location mSourceLocation{};
        FGPassType mType{ FGPassType::eGraphics };
        rhi::CommandListHandle mCommandList{};

        bool mIsAlive{ true };

        /**
         * Nothing needs what it writes ( FGOptimizationBits::CullPasses ). mIsAlive stays the switch for
         * others; culling never changes it. A kept-alive pass counts as an output, such as a debug view
         * that is looked at in a capture.
         */
        bool mIsCulled{};
        bool mKeepAlive{};

        /** Asked once per frame, before the frame is planned ( FGTask::RunsWhen ); empty runs always. */
        eastl::function<bool()> mRunsWhen{};
        bool mHasWork{ true }; /**< This frame's answer. */
        bool mHasRecorded{};   /**< In this frame. */

        FGExecutionPolicy mExecutionPolicy{ FGExecutionPolicy::ePerFrame };

        /**
         * Preferred queue. Video passes always run on their own queue; compute-tagged
         * passes leave graphics only while async compute is enabled and they qualify.
         */
        rhi::QueueType mQueue{ rhi::QueueType::eGraphics };

        /** Wraps the task's typed callback (FGTask::Executes). */
        eastl::function<void( FGPassRecording &, core::Blackboard & )> mExecuteCallback{};

        /** Colour targets the pass also samples or copies while it records ( FGTask::SwitchableTarget ). */
        eastl::fixed_vector<FGResourceHandle, kMaxResources> mSwitchableTargets{};

        // What it does to resources. Views count as the texture whose memory they show.
        FGResourceUses mUses{};
        eastl::vector<FGListUse> mListUses{};

        FGResourceUses mFrameUses{}; /**< What mListUses stand for in this frame. */
        FGResourceUses mPreviousFrameUses{};

        /**
         * This frame's read groups ( FrameGraph::PlanReadGroups ): for each resource the pass
         * reads, the scope of the whole run of reads the read belongs to. Rebuilt every Execute().
         */
        eastl::vector<eastl::pair<FGResourceHandle, FGBarrierHistory>> mReadGroups{};

        /**
         * Resources this pass bound (descriptor or device address) without declaring
         * them. Recorded by FGPassRecording; culling treats them as reads, so a
         * bindless consumer can never lose its producer.
         */
        ankerl::unordered_dense::set<FGResourceHandle> mUndeclaredUses{};

        /** The graph's pipelines that it bound when it recorded last, for whoever looks at the graph ( FGSnapshotPass::mShaders ). */
        eastl::vector<FGResourceHandle> mPipelines{};

        FGPassStatistics mStatistics{};
    };

    /** The passes of a graph, in the order they were added. Each keeps its place in memory. */
    class FGPassList final {
    public:
        /** Throws when the name is taken. */
        auto Add( FGPass pass ) -> FGPass &;

        /** Calls @p visit with each pass, in the order they were added. */
        template<typename Visitor>
        auto ForEach( Visitor &&visit ) const -> void {
            for ( const auto &pass: mPasses ) {
                visit( *pass );
            }
        }

        MKT_NODISCARD auto GetCount() const -> core::u32;
        MKT_NODISCARD auto Get( FGPassIndex index ) const -> FGPass &;

        /** Null when there is none of that name. */
        MKT_NODISCARD auto Find( eastl::string_view name ) const -> FGPass *;

    private:
        eastl::vector<eastl::unique_ptr<FGPass>> mPasses{};
        ankerl::unordered_dense::map<eastl::string, FGPassIndex> mNames{};
    };

    /** Visits what a pass does to resources in this frame, as ( handle, use ). Uses of this frame stand before the others. */
    template<typename Visitor>
    auto ForEachPassUse( const FGPass &pass, Visitor &&visit ) -> void {
        for ( const auto &[handle, use]: pass.mUses ) {
            if ( !pass.mFrameUses.contains( handle ) ) {
                visit( handle, use );
            }
        }

        for ( const auto &[handle, use]: pass.mFrameUses ) {
            visit( handle, use );
        }
    }

    /** Whether it records something in this frame. */
    MKT_NODISCARD auto IsPassExecutable( const FGPass &pass ) -> bool;

    /** Of the largest texture a pass writes; zero for one that writes none. */
    MKT_NODISCARD auto GetPassOutputSize( const FGPass &pass, const FGResources &resources ) -> core::uint2;

    /**
     * Adds a use to those of a pass.
     * @param uses FGPass::mUses or FGPass::mFrameUses.
     * @param storage The resource itself, not a view of it.
     */
    auto AddPassUse( const FGPass &pass, FGResourceUses &uses, const FGResource &storage, FGPipelineStage stage, FGResourceAccess access ) -> void;

}// namespace mikoto::graphics

#endif// MIKOTO_FRAME_GRAPH_FG_TASK_HH
