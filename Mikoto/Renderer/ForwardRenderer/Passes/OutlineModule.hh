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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_OUTLINE_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_OUTLINE_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/OutlineSet.hh>
#include <Renderer/ForwardRenderer/Passes/ActorMaskPass.hh>

namespace mikoto::renderer {

    /**
     * Draws the outlines of one OutlineSet over the presented image. A view has two of these: the
     * scene's OutlineComponents and, above them, the editor's selection.
     *
     * Adapts Ben Golus's antialiased silhouette and separable jump flood
     * ( https://gist.github.com/bgolus/a18c1a3fc9af2d73cc19169a809eb195 ):
     *
     *   mask     group and style of every outlined actor, without depth testing ( ActorMaskPass )
     *   visible  the same actors again, tested against the scene's depth
     *   resolve  the mask's top group per pixel, its style, its share of the samples and how far
     *            away it is where it is visible
     *   seeds    subpixel positions of each group's edges
     *   flood    the nearest seed of every pixel, in jumps of decreasing powers of two
     *   overlay  distance to that seed against the width of its style, faded where something
     *            stands in front of the edge or of the line itself
     *
     * The mask keeps the actors whole, so a wall in front of one never gets a line of its own.
     * Every pass returns early while the set is empty; the visible ones also while every line
     * shows through what is in front of it.
     */
    class OutlineModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Selection" };

        /** @param name prefixes the passes and resources, so both instances share a graph. */
        OutlineModule( eastl::string_view name, rhi::RenderResolution resolution );

        /** Mask, seeds and distances. Register after the scene's geometry and the camera. */
        auto RegisterMasks( FrameGraph &graph, rhi::Multisampling samples ) -> void;

        /** The lines, over the final image. Register after presentation, before its transition. */
        auto RegisterOverlay( FrameGraph &graph ) -> void;

        /** What is outlined; filled before every frame. */
        MKT_NODISCARD auto GetSet() -> OutlineSet &;

        /** Draws the outlined actors; takes the view's scene, camera, geometry and drawers. */
        MKT_NODISCARD auto GetMaskPass() -> ActorMaskPass &;

    private:
        // [Internal usage]
        auto RegisterStyles( FrameGraph &graph ) -> void;
        auto RegisterMask( FrameGraph &graph, rhi::Multisampling samples ) -> void;
        auto RegisterVisibleActors( FrameGraph &graph ) -> void;
        auto RegisterResolve( FrameGraph &graph, rhi::Multisampling samples ) -> void;
        auto RegisterSeeds( FrameGraph &graph ) -> void;
        auto RegisterJumpFlood( FrameGraph &graph ) -> void;

        auto BeginRender( RasterContext &context, FGTextureHandle target, FGPipelineHandle pipeline,
            rhi::Color clear, rhi::LoadOp load = rhi::LoadOp::eClear ) const -> void;

        MKT_NODISCARD auto NeedsVisibleActors() const -> bool;
        MKT_NODISCARD auto CreateTarget( FrameGraph &graph, eastl::string_view name, rhi::Format format,
            rhi::Multisampling samples = rhi::Multisampling::eMsaaX1 ) const -> FGTextureHandle;
        MKT_NODISCARD auto CreatePipeline( FrameGraph &graph, eastl::string_view name, core::cstr fragment,
            rhi::Format format, bool blend = false ) const -> FGPipelineHandle;
        MKT_NODISCARD auto GetName( eastl::string_view name ) const -> eastl::string;

    private:
        eastl::string mName{};
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        // What is outlined.
        OutlineSet mSet{};
        ActorMaskPass mMaskPass;
        BufferUploadBatch mUploads{};

        // Graph resources.
        FGBufferHandle mStyleBuffer{};
        FGTextureHandle mMask{};
        FGTextureHandle mVisibleActors{};
        FGTextureHandle mVisibleDepth{};
        FGTextureHandle mSilhouette{};
        eastl::array<FGTextureHandle, 2> mSeeds{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_OUTLINE_MODULE_HH
