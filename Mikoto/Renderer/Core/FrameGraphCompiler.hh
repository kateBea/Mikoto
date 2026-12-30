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

#ifndef MIKOTO_RENDERER_FRAME_GRAPH_COMPILER_HH
#define MIKOTO_RENDERER_FRAME_GRAPH_COMPILER_HH

#include <EASTL/span.h>
#include <EASTL/utility.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/fixed_vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/ReferenceCounted.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Core/FrameGraphTypes.hh>

namespace mikoto::renderer {

    // Forward declarations
    class FrameGraph;
    struct FGNodeControl;
    class FGResourceManager;

    /** The passes that will run, in their order. */
    struct FGExecutionPlan : public core::ReferenceCounted<FGExecutionPlan> {
        /**
         * Pass names in execution order. Barriers are not part of the plan: they depend on the
         * passes that execute and are resolved from the pass declarations when recording.
         */
        eastl::vector<eastl::string> mSortedPasses{};
    };

    /** Turns declared passes into an execution plan: finds the dependencies and drops passes nobody needs. */
    class FGCompiler final {
    public:
        explicit FGCompiler( rhi::IGpuDevice* device );

        /** Builds the execution plan and joins creation of dirty GPU resources. */
        MKT_NODISCARD auto Compile( FrameGraph& graph ) -> core::Ref<FGExecutionPlan>;

    private:
        // [Internal usage]
        auto BuildNodeEdges() -> void;
        auto CullGraphNodes() -> void;
        auto BuildResources() -> void;

        /** A new resource and the bytes it starts with. */
        struct ResourceContents {
            core::Ref<core::Resource> mResource{};
            memory::BufferSpanHandle mBytes{};
        };

        /** Writes them on the graphics queue and waits for it: a pass on another queue may be the first to read. */
        auto WriteContents( eastl::span<ResourceContents> contents ) -> void;

        // Builds the pass order; native recording contexts remain graph runtime state.
        auto BuildExecutionContext() -> void;

    private:
        FrameGraph *mGraph{ nullptr  };
        FGNodeControl *mNodeControl{ nullptr };
        FGResourceManager *mResources{ nullptr  };

        rhi::IGpuDevice* mDevice{ nullptr };

        core::Ref<FGExecutionPlan> mExecutionPlan{};
    };

}

#endif//MIKOTO_RENDERER_FRAME_GRAPH_COMPILER_HH
