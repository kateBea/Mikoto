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
#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_SELECTION_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_SELECTION_MODULE_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Core/OutlineSet.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/ForwardRenderer/Passes/MousePickingModule.hh>

namespace mikoto::renderer {
    namespace rhi {
        class IGpuDevice;
    }

    class FrameGraph;
    class CompatibilityEnvironmentModule;
    class CompatibilityFrameModule;
    class CompatibilityGeometryModule;
    struct CompatibilityTargets;

    /** Visible entity IDs ( picking, rectangle selection ), the scene's outlines and the selection's. */
    class CompatibilitySelectionModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Selection" };

        static constexpr eastl::string_view kSelectionPass{ "Compatibility.Selection" };
        static constexpr eastl::string_view kOutlinePass{ "Compatibility.Outline" };


        /** Creates the ID targets and registers the ID and outline passes; the outline reads @p display. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets, FGTextureHandle display,
            const CompatibilityGeometryModule &geometry, const CompatibilityEnvironmentModule &environment,
            const CompatibilityFrameModule &frame ) -> void;

        auto SetDevice( rhi::IGpuDevice *device ) -> void { mDevice = device; }
        auto SetOutputForPreview( bool preview ) -> void { mOutputForPreview = preview; }

        /** What the outline pass draws around; filled before every frame. */
        MKT_NODISCARD auto GetSelection() -> OutlineSet & { return mSelection; }
        MKT_NODISCARD auto GetSceneOutlines() -> OutlineSet & { return mSceneOutlines; }

        /** The executed graph's ID image, read back on the CPU after submission. */
        auto SetImage( rhi::TextureHandle image ) -> void;

        auto Cancel() -> void;

        MKT_NODISCARD auto NeedsIds() const -> bool { return mPending.has_value(); }
        MKT_NODISCARD auto Request( const ReadPixelViewportInfo &viewport, rhi::Extent2D size ) -> bool;

        /** Returns the completed pick result and clears the pending request. */
        MKT_NODISCARD auto GetPickResult() -> eastl::optional<core::u32>;
        MKT_NODISCARD auto ReadRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32>;

    private:
        // [Internal usage]
        auto ReadRegion( core::uint2 offset, rhi::Extent2D size, eastl::span<core::uint2> pixels ) const -> bool;

    private:
        rhi::IGpuDevice *mDevice{};
        rhi::TextureHandle mImage{};
        FGPipelineHandle mOutlinePipeline{};
        OutlineSet mSelection{};
        OutlineSet mSceneOutlines{};
        bool mOutputForPreview{};
        eastl::optional<ReadPixelViewportInfo> mPending{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_SELECTION_MODULE_HH
