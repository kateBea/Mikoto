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

#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_TEXT_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_TEXT_MODULE_HH

#include <EASTL/string_view.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Gui/FixedCanvasStream.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Text/SceneTexts.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class FGTask;
    class FrameGraph;
    class RasterContext;
    struct CompatibilityTargets;

    /**
     * The scene's text components: text in the world inside the scene pass, screen text over the display
     * image. The material graphs of texts are left out; their constant colours show.
     */
    class CompatibilityTextModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Text" };

        static constexpr eastl::string_view kScreenPass{ "Compatibility.ScreenText" };

        /** Creates the pipelines and the quads' buffer with its upload pass, which must come before the scene pass. */
        auto Register( FrameGraph &graph, const CompatibilityTargets &targets ) -> void;

        /** Registers the pass that draws screen text over @p display. */
        auto RegisterScreenText( FrameGraph &graph, const CompatibilityTargets &targets, FGTextureHandle display ) -> void;

        /** Declares what DrawWorldText reads. */
        auto DeclareReads( FGTask &task ) const -> void;

        /** Lays out this frame's texts and wakes the passes they need. */
        auto Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, rhi::Extent2D size ) -> void;

        /** Draws the world's text into the running scene pass. */
        auto DrawWorldText( RasterContext &context, const CompatibilityTargets &targets ) const -> void;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxQuads{ 16384 };

    private:
        // [Internal usage]
        auto AddScreenTexts( const scene::Camera *camera, rhi::Extent2D size ) -> void;

    private:
        SceneTexts mTexts{};

        // This frame's quads.
        FixedCanvasStream mStream{ kMaxQuads };
        FixedCanvasPart mWorld{};
        FixedCanvasPart mScreen{};

        FixedCanvasPipelines mWorldPipelines{};
        FixedCanvasPipelines mScreenPipelines{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_TEXT_MODULE_HH
