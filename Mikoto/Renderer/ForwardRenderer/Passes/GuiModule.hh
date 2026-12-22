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

namespace mikoto::renderer {

    class GuiModule final {
    public:
        explicit GuiModule( rhi::RenderResolution resolution );

        auto SetScene( const scene::World* scene ) -> void;
        auto SetCamera( const scene::Camera* camera ) -> void;

        auto RegisterUploadPass( FrameGraph& graph ) -> void;
        auto RegisterRenderPass( FrameGraph& graph ) -> void;

    private:
        // [Internal types]
        using Quad = CanvasQuad;

        static constexpr core::usize kMaxQuads{ 65536 };

        // The canvas shader's quad kinds: a textured sprite samples its texture by UV.
        static constexpr core::u32 kSpriteQuadKind{ 1 };

    private:
        // [Internal usage]
        auto Upload( TransferContext& ctx ) -> void;

        /** Adds the scene's sprites and tile maps to the world quads. */
        template<typename TextureID>
        auto EmitSprites( TextureID &&textureID, bool &truncated ) -> void;

    private:
        FGBufferHandle mBuffer{};
        FGSamplerHandle mSampler{};

        // Quads of the frame; world ones first.
        eastl::vector<Quad> mQuads{};
        core::u32 mWorldQuads{};

        FontHandle mDefaultFont{};
        bool mReportedCapacity{};

        const scene::World* mScene{};
        const scene::Camera* mCamera{};

        rhi::RenderResolution mResolution { rhi::RenderResolution::e1080P };
    };

}// namespace mikoto

#endif//MIKOTO_RENDERER_FORWARD_RENDERER_GUI_MODULE_HH

