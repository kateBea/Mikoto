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

#ifndef MIKOTO_FRAME_GRAPH_FG_COMPILER_HH
#define MIKOTO_FRAME_GRAPH_FG_COMPILER_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Resource.hh>
#include <Core/Types.hh>

#include <Memory/BufferSpan.hh>

#include <FrameGraph/FGDescriptions.hh>
#include <FrameGraph/FGResources.hh>
#include <FrameGraph/FGTask.hh>
#include <FrameGraph/FGTypes.hh>

#include <Rhi/GpuDevice.hh>
#include <Rhi/Types.hh>

namespace mikoto::graphics {
    class ShaderLibrary;

    /**
     * Which earlier passes a use has to wait for. The only place that knows the rule:
     * - A read waits for the last writer.
     * - A write waits for the last writer and for everyone who read since.
     * - Writers that may overlap ( FGResourceAccess::eWriteConcurrent ) form a run while nobody reads between them. Each
     *   waits for what came before the run, never for another one of it, and whoever comes after waits for all of them.
     *
     * A pass only ever waits for passes that were added before it, so the order of adding is always a valid one.
     */
    class FGDependencyTracker final {
    public:
        explicit FGDependencyTracker( core::u32 passCount );

        /**
         * For every use of every pass, in the order the passes were added.
         * @param storage What tells resources apart: two names of one storage are the same resource.
         */
        auto Use( FGPassIndex pass, const void *storage, FGResourceAccess access ) -> void;

        MKT_NODISCARD auto GetDependencies( FGPassIndex pass ) const -> const eastl::vector<FGPassIndex> &;

    private:
        // [Internal types]

        // Who used a resource so far.
        struct Users {
            eastl::optional<FGPassIndex> mWriter{};
            eastl::vector<FGPassIndex> mReaders{}; /**< since the last write */

            // The open run of writers that may overlap, and what all of them wait for.
            eastl::vector<FGPassIndex> mRun{};
            eastl::vector<FGPassIndex> mBeforeRun{};
        };

    private:
        // [Internal usage]
        auto Require( FGPassIndex pass, FGPassIndex earlier ) -> void;
        auto RequireAll( FGPassIndex pass, const eastl::vector<FGPassIndex> &earlier ) -> void;

    private:
        eastl::vector<eastl::vector<FGPassIndex>> mDependencies{};
        ankerl::unordered_dense::map<const void *, Users> mUsers{};
    };

    /** What compiling finds out: in which order the passes run, and who waits for whom. */
    struct FGExecutionPlan {
        eastl::vector<FGPassIndex> mOrder{};

        /** For each place in the order, the earlier places it waits for. */
        eastl::vector<eastl::vector<core::u32>> mDependencies{};

        core::u32 mCulledPassCount{};

        /** Another number for each plan. A place in the order of one plan means nothing in another. */
        core::u64 mVersion{};
    };

    /** Turns declared passes into an execution plan, and makes the GPU's objects they need. */
    class FGCompiler final {
    public:
        explicit FGCompiler( rhi::IGpuDevice *device, ShaderLibrary *shaderLibrary, FrameGraphFlags flags );

        /** Everything: the plan, then the objects that are missing. */
        MKT_NODISCARD auto Compile( FGPassList &passes, FGResources &resources, FGOptimizations optimizations ) -> FGExecutionPlan;

        /**
         * Only the plan, when the uses of a frame have changed. Marks the passes that nobody needs ( FGPass::mIsCulled ).
         * @param optimizations With AsyncCompute only while the device has a compute queue beside the graphics one.
         */
        MKT_NODISCARD auto MakePlan( FGPassList &passes, const FGResources &resources, FGOptimizations optimizations ) -> FGExecutionPlan;

    private:
        // [Internal types]

        /** A new resource and the bytes it starts with. */
        struct ResourceContents {
            core::Ref<core::Resource> mResource{};
            memory::BufferSpanHandle mBytes{};
        };

    private:
        // [Internal usage]

        // The plan.

        /** The order of adding, and the passes each one waits for. */
        MKT_NODISCARD static auto FindDependencies( const FGPassList &passes, const FGResources &resources ) -> FGExecutionPlan;

        /** Puts passes side by side that don't wait for each other. */
        auto OrderPasses( FGExecutionPlan &plan, const FGPassList &passes, const FGResources &resources, FGOptimizations optimizations ) -> void;

        /** Returns how many passes lead to no output. */
        MKT_NODISCARD static auto CullPasses( FGPassList &passes, const FGResources &resources, FGOptimizations optimizations ) -> core::u32;

#if MIKOTO_DEBUG
        /** Checks a finished order without the tracker. */
        static auto CheckOrder( const FGExecutionPlan &plan, const FGPassList &passes, const FGResources &resources ) -> void;
#endif

        /** Writes the passes and who waits for whom as a picture for Graphviz. */
        static auto DumpHierarchy( const FGExecutionPlan &plan, const FGPassList &passes ) -> void;

        // The objects.
        auto BuildResources( FGResources &resources ) -> void;

        /** Writes them on the graphics queue and waits for it: a pass on another queue may be the first to read. */
        auto WriteContents( eastl::span<ResourceContents> contents ) -> void;

        /** @param pipeline For a shader table, the one it belongs to. */
        MKT_NODISCARD auto CreateResource( FGResource &resource, rhi::PipelineHandle pipeline = {} ) -> core::Ref<core::Resource>;
        MKT_NODISCARD auto CreatePipeline( const FGPipelineDescription &description ) -> rhi::PipelineHandle;

        // Pipeline layout and vertex input of a fixed-slot pipeline ( devices without bindless tables ).
        MKT_NODISCARD auto CreateExplicitLayout( const FGPipelineDescription &description ) -> rhi::PipelineLayoutHandle;
        MKT_NODISCARD auto CreateInputLayout( const FGPipelineDescription &description, const rhi::ShaderModuleHandle &vertex ) -> rhi::InputLayoutHandle;

    private:
        rhi::IGpuDevice *mDevice{};
        ShaderLibrary *mShaderLibrary{};
        FrameGraphFlags mFlags{};

        rhi::PipelineLayoutHandle mBindlessLayout{}; /**< Empty without bindless tables. */
        core::u64 mPlanCount{};
        bool mReportsOrder{}; /**< The next order is logged. */
    };
}// namespace mikoto::graphics

#endif// MIKOTO_FRAME_GRAPH_FG_COMPILER_HH
