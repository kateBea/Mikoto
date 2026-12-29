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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_DISPLAY_EFFECTS_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_DISPLAY_EFFECTS_MODULE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Core/FrameGraph.hh>

#include <Scene/Camera.hh>

namespace mikoto::renderer {

    /** The vignette's resources in the graph. */
    struct DisplayEffectsModuleInfo {
        /** Camera vignette: shape mask followed by the color composite. */
        FGTextureHandle mVignetteShapeTarget{};
        FGTextureHandle mVignetteCompositeTarget{};
        FGPipelineHandle mVignetteShapePipeline{};
        FGPipelineHandle mVignetteCompositePipeline{};
        bool mVignetteEnabled{};
    };

    /** Effects of a lens and a screen, such as the vignette. */
    class DisplayEffectsModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Post processing" };

        explicit DisplayEffectsModule( rhi::RenderResolution resolution );

        auto SetScene( const scene::World *scene ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;

        auto SetMultisampling( rhi::Multisampling multisampling ) -> void;

        auto RegisterVignetteShapeRenderPass( FrameGraph& graph ) -> void;
        auto RegisterVignetteShapeCompositePass( FrameGraph& graph ) -> void;

    private:
        const scene::World* mScene{};
        const scene::Camera* mCamera{};
        rhi::RenderResolution mResolution { rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_DISPLAY_EFFECTS_MODULE_HH
