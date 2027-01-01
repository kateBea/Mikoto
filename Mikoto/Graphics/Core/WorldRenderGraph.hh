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

#ifndef MIKOTO_GRAPHICS_WORLD_RENDER_GRAPH_HH
#define MIKOTO_GRAPHICS_WORLD_RENDER_GRAPH_HH

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>

#include <FrameGraph/GpuProfiler.hh>

namespace mikoto::graphics {

    class FGResourcePreparationContext;
    class FrameGraph;

    // =================================================
    // Extensions
    // =================================================

    /**
     * Render state a feature in another module keeps per world ( particles' GPU simulation ),
     * held by WorldRenderState: made on first use by GetExtension<T>(), which constructs
     * T( WorldRenderState & ), and destroyed with the world's render state. A type names itself
     * with a static kExtensionKey, whose address tells the extensions apart.
     */
    class IWorldRenderExtension {
    public:
        /** The world's origin moved: world-space data it keeps on the GPU is stale. */
        virtual auto Invalidate() -> void {}

        virtual ~IWorldRenderExtension() = default;
    };

    // =================================================
    // The graph of a world
    // =================================================

    /** A world's own frame graph: work done once per frame for the world, before
     * any of its views. The first view that prepares in a frame prepares it, and the first view
     * that executes runs it ahead of its own graph. Views import the same shared storages, which
     * carry access history from this graph into theirs.
     *
     * Work holds only world-owned data: a view may close while the world lives on.
     */
    class WorldRenderGraph {
    public:
        using Registration = eastl::function<void( FrameGraph & )>;
        using Preparation = eastl::function<void( FGResourcePreparationContext &, core::Blackboard & )>;

        /** @param name What GPU profiles call it. */
        explicit WorldRenderGraph( core::cstr name = "World" );

        /** Adds named work once; new work rebuilds the graph at the next Prepare. */
        auto AddWork( eastl::string_view name, Registration registration, Preparation preparation ) -> void;

        /** Builds the graph again at the next Prepare ( work whose registration changed ). */
        auto RequestRebuild() -> void { mRebuild = true; }

        /** Builds the graph when its work changed; the first call in @p frame runs the preparations. */
        auto Prepare( core::u64 frame ) -> void;

        /** The first call in @p frame executes the graph; later calls do nothing. */
        auto Execute( core::u64 frame ) -> void;

        MKT_NODISCARD auto HasWork( eastl::string_view name ) const -> bool;

        /** The graph's view in GPU profiles ( GpuView::mID ). */
        MKT_NODISCARD auto GetGpuView() const -> core::u32;

        ~WorldRenderGraph();

    private:
        // [Internal types]
        struct Work {
            eastl::string mName{};
            Registration mRegistration{};
            Preparation mPreparation{};
        };

    private:
        eastl::vector<Work> mWork{};
        eastl::unique_ptr<FrameGraph> mGraph{};
        core::cstr mName{};
        core::u32 mGpuView{ GpuView::kNone };
        bool mRebuild{};
        core::u64 mPreparedFrame{ ~core::u64{} };
        core::u64 mExecutedFrame{ ~core::u64{} };
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_WORLD_RENDER_GRAPH_HH
