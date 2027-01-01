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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_GUI_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_GUI_MODULE_HH

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Gui/Canvas.hh>
#include <Renderer/Gui/CanvasStream.hh>
#include <Renderer/Gui/WorldPainter.hh>

namespace mikoto::renderer {

    /** Draws canvases, sprites and text that games put in the world. */
    class GuiModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Interface" };

        explicit GuiModule( rhi::RenderResolution resolution );

        /** @param showsOverlays Whether its canvases over the whole picture are drawn. */
        auto SetScene( const scene::World* scene, bool showsOverlays = true ) -> void;
        auto SetCamera( const scene::Camera* camera ) -> void;

        auto RegisterUploadPass( FrameGraph& graph ) -> void;
        auto RegisterRenderPass( FrameGraph& graph ) -> void;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxQuads{ 65536 };

    private:
        // [Internal usage]
        auto Upload( TransferContext& ctx ) -> void;

        /** What stands in the world, then the picture's large pixels, then what is on the screen. */
        auto RegisterWorldPass( FrameGraph& graph ) -> void;
        auto RegisterPixelArtPasses( FrameGraph& graph ) -> void;
        auto RegisterOverlayPass( FrameGraph& graph ) -> void;

        /** Draws a part of the stream over the presented image. */
        auto DrawQuads( RasterContext& ctx, core::Blackboard& blackboard, FGPipelineHandle pipeline, core::u32 first, core::u32 count ) -> void;

    private:
        FGSamplerHandle mSampler{};

        // Quads of the frame; world ones first.
        CanvasStream mStream{ kMaxQuads };
        core::u32 mWorldQuads{};

        WorldPainter mPainter{};
        bool mReportedCapacity{};
        bool mShowsOverlays{ true };

        const scene::World* mScene{};
        const scene::Camera* mCamera{};

        rhi::RenderResolution mResolution { rhi::RenderResolution::e1080P };
    };

}// namespace mikoto

#endif//MIKOTO_RENDERER_FORWARD_RENDERER_GUI_MODULE_HH

