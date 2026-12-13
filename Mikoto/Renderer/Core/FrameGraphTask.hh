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
// Declarative task API modelled on Daxa's TaskGraph inline tasks:
// https://github.com/Ipotrick/Daxa/blob/master/include/daxa/utils/task_graph.hpp
//
//  graph.AddTask( FGTask::Compute( "Blur" )
//      .Reads( source )
//      .Writes( target )
//      .Executes( []( ComputeContext &ctx ) { ... } ) );
//
// The callback's first parameter picks its context (CommandContext.hh) and must match
// the task kind: RasterContext, ComputeContext, RayTracingContext, TransferContext,
// VideoContext or GeneralContext. A second core::Blackboard & parameter is optional.
// Each kind accepts only the stages its commands reach ( IsStageAllowed ), and stage-less
// accesses default to the kind's main stage.
//
// Declarations are static: they are recorded when the task is added. Per-frame
// refinement (imports, resources that change every frame) goes through
// FrameGraph::SetFrameResourceSetup / AddFrameResourceSetup.
// =================================================

#ifndef MIKOTO_RENDERER_CORE_FRAME_GRAPH_TASK_HH
#define MIKOTO_RENDERER_CORE_FRAME_GRAPH_TASK_HH

#include <tuple>
#include <type_traits>

#include <EASTL/fixed_vector.h>
#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    class FGPassRecording;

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

    /** The context type a task callback takes as its first parameter. */
    template<typename Callback>
    using FGCallbackContext = std::remove_cvref_t<std::tuple_element_t<0, typename FGCallableTraits<std::decay_t<Callback>>::ArgumentList>>;

    /** One resource access declared by a task. */
    struct FGTaskUse {
        FGResourceHandle mHandle{};
        FGResourceType mType{ FGResourceType::eTexture };
        FGPipelineStage mStage{ FGPipelineStage::eUnknown };
        FGResourceAccess mAccess{ FGResourceAccess::eNone };
    };

    class FGTask final {
    public:
        using ExecuteCallback = eastl::function<void( FGPassRecording &, core::Blackboard & )>;

        static constexpr core::u32 kMaxUses{ 32 };

        /** Draw work; stage-less accesses default to the pixel shader. */
        MKT_NODISCARD static auto Raster( eastl::string_view name ) -> FGTask;

        MKT_NODISCARD static auto Compute( eastl::string_view name ) -> FGTask;

        /** Ray dispatches and acceleration-structure builds; stage-less accesses default to
         * the ray-tracing shader stages. */
        MKT_NODISCARD static auto RayTracing( eastl::string_view name ) -> FGTask;

        MKT_NODISCARD static auto Transfer( eastl::string_view name ) -> FGTask;

        MKT_NODISCARD static auto Video( eastl::string_view name ) -> FGTask;

        /** Records nothing and may declare any stage, e.g. a layout transition for consumers
         * outside the graph. Every use names its stage. */
        MKT_NODISCARD static auto General( eastl::string_view name ) -> FGTask;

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

        auto ColorAttachment( FGTextureHandle texture ) -> FGTask &;
        auto DepthAttachment( FGTextureHandle texture, FGResourceAccess access = FGResourceAccess::eWrite ) -> FGTask &;
        auto IndirectArguments( FGBufferHandle buffer ) -> FGTask &;
        auto IndexBuffer( FGBufferHandle buffer ) -> FGTask &;
        auto VertexBuffer( FGBufferHandle buffer ) -> FGTask &;

        /** Ray queries / trace rays against an acceleration structure. */
        auto Reads( FGPipelineStage stage, FGAccelerationStructureHandle structure ) -> FGTask &;

        /** Builds or refits an acceleration structure. */
        auto Builds( FGAccelerationStructureHandle structure ) -> FGTask &;

        /** Dispatches a denoiser (vendor SDK work inside the task). */
        auto Denoises( FGDenoiserHandle denoiser ) -> FGTask &;

        /** Explicit stage and access, for accesses chosen at run time
         * (e.g. a depth target that is written only with MSAA). */
        auto Uses( FGPipelineStage stage, FGTextureHandle texture, FGResourceAccess access ) -> FGTask &;
        auto Uses( FGPipelineStage stage, FGBufferHandle buffer, FGResourceAccess access ) -> FGTask &;
        auto Uses( FGPipelineStage stage, FGAccelerationStructureHandle structure, FGResourceAccess access ) -> FGTask &;
        auto Uses( FGPipelineStage stage, FGDenoiserHandle denoiser, FGResourceAccess access ) -> FGTask &;

        auto CopySource( FGTextureHandle texture ) -> FGTask &;
        auto CopySource( FGBufferHandle buffer ) -> FGTask &;
        auto CopyDestination( FGTextureHandle texture ) -> FGTask &;
        auto CopyDestination( FGBufferHandle buffer ) -> FGTask &;

        /** Preferred queue (Daxa's uses_queue). Graphics unless async compute is enabled. */
        auto UsesQueue( rhi::QueueType queue ) -> FGTask &;

        /** Never culled, e.g. a debug view only inspected in captures. */
        auto KeepAlive( bool keepAlive = true ) -> FGTask &;

        /** Sets the work recorded when the task executes. The callback takes the context of
         * the task's kind (see the file comment) and optionally the graph's blackboard.
         */
        template<typename Callback>
        auto Executes( Callback callback ) -> FGTask & {
            using Context = FGCallbackContext<Callback>;

            RequirePassType( Context::kPassType );

            mCallback = [callback = eastl::move( callback )]( FGPassRecording &recording, core::Blackboard &blackboard ) mutable {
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

        MKT_NODISCARD auto GetName() const -> eastl::string_view;
        MKT_NODISCARD auto GetPassType() const -> FGPassType;
        MKT_NODISCARD auto GetQueue() const -> rhi::QueueType;
        MKT_NODISCARD auto GetUses() const -> const eastl::fixed_vector<FGTaskUse, kMaxUses> &;
        MKT_NODISCARD auto GetCallback() const -> const ExecuteCallback &;
        MKT_NODISCARD auto IsKeptAlive() const -> bool;

    private:
        FGTask( eastl::string_view name, FGPassType type, FGPipelineStage defaultStage );

        auto Use( FGResourceHandle handle, FGResourceType type, FGPipelineStage stage, FGResourceAccess access ) -> FGTask &;

        // Throws when a callback's context does not belong to this task's kind.
        auto RequirePassType( FGPassType contextType ) const -> void;

    private:
        eastl::string mName{};
        FGPassType mPassType{ FGPassType::eGraphics };
        FGPipelineStage mDefaultStage{ FGPipelineStage::ePixelShader };
        rhi::QueueType mQueue{ rhi::QueueType::eGraphics };

        eastl::fixed_vector<FGTaskUse, kMaxUses> mUses{};
        ExecuteCallback mCallback{};

        bool mKeepAlive{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_TASK_HH
