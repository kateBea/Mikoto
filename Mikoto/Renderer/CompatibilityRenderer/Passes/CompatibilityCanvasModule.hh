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

#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_CANVAS_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_CANVAS_MODULE_HH

#include <EASTL/string_view.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Gui/FixedCanvasStream.hh>
#include <Renderer/Gui/WorldPainter.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class FrameGraph;
    struct CompatibilityTargets;

    /** Over the finished image: sprites, tile maps and canvases in the world, then the picture's large pixels, then the canvases on
     * the screen. What GuiModule is for the forward renderer. */
    class CompatibilityCanvasModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Interface" };

        auto Register( FrameGraph &graph, const CompatibilityTargets &targets, FGTextureHandle display ) -> void;

        /** Gathers this frame's quads and wakes the passes they need. */
        auto Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, const CompatibilityTargets &targets ) -> void;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxQuads{ 65536 };
        static constexpr eastl::string_view kWorldPass{ "Compatibility.WorldCanvas" };
        static constexpr eastl::string_view kScreenPass{ "Compatibility.ScreenCanvas" };
        static constexpr eastl::string_view kPixelCopyPass{ "Compatibility.PixelArtCopy" };
        static constexpr eastl::string_view kPixelPass{ "Compatibility.PixelArt" };

    private:
        // [Internal usage]
        auto RegisterPixelArt( FrameGraph &graph, const CompatibilityTargets &targets, FGTextureHandle display ) -> void;

    private:
        WorldPainter mPainter{};

        // This frame's quads.
        FixedCanvasStream mStream{ kMaxQuads };
        FixedCanvasPart mWorld{};
        FixedCanvasPart mScreen{};

        FixedCanvasPipelines mWorldPipelines{};
        FixedCanvasPipelines mScreenPipelines{};

        // Large pixels.
        FGTextureHandle mPixelCopy{};
        FGPipelineHandle mPixelPipeline{};
        core::f32 mPixelBlock{};// A large pixel's side, in the image's pixels.
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_CANVAS_MODULE_HH
