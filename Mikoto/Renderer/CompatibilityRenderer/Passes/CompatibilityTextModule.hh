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

#include <EASTL/array.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Gui/CanvasText.hh>
#include <Renderer/Rhi/Texture.hh>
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

    /** One instance of CompatibilityText_Vert.slang: a quad with the glyph it shows. */
    struct CompatibilityTextQuad {
        CanvasQuad mQuad{};

        // A letter's curves in its page.
        core::float4 mBandTransform{};
        core::uint4 mBands{};
        core::u32 mStrokeStart{};
        core::u32 mStrokeCount{};
        core::uint2 mPadding{};
    };

    /**
     * The scene's text components: text in the world inside the scene pass, screen text over the display
     * image. The material graphs of texts are left out; their constant colours show.
     */
    class CompatibilityTextModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Text" };

        static constexpr eastl::string_view kUploadPass{ "Compatibility.TextUpload" };
        static constexpr eastl::string_view kScreenPass{ "Compatibility.ScreenText" };

        /** Creates the pipelines and the quads' buffer with its upload pass, which must come before the scene pass. */
        auto Register( FrameGraph &graph, const CompatibilityTargets &targets ) -> void;

        /** Registers the pass that draws screen text over @p display. */
        auto RegisterScreenText( FrameGraph &graph, const CompatibilityTargets &targets, FGTextureHandle display ) -> void;

        /** Declares what DrawWorldText reads. */
        auto DeclareReads( FGTask &task ) const -> void;

        /** Lays out this frame's texts and wakes the passes they need.
         * @param isFlipped whether the display image is upside down in clip space, as OpenGL's previews are.
         */
        auto Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, rhi::Extent2D size, bool isFlipped ) -> void;

        /** Draws the world's text into the running scene pass. */
        auto DrawWorldText( RasterContext &context, const CompatibilityTargets &targets ) const -> void;

    private:
        // [Internal types]

        // Consecutive quads with the same textures.
        struct Batch {
            eastl::array<rhi::TextureHandle, 3> mTextures{};// A page's curves, bands and stroke curves, or a picture.
            core::u32 mFirst{};
            core::u32 mCount{};
            bool mIsLetters{};
        };

        struct Pipelines {
            FGPipelineHandle mLetters{};
            FGPipelineHandle mPictures{};
        };

        // [Internal constants]
        static constexpr core::usize kMaxQuads{ 16384 };

    private:
        // [Internal usage]
        MKT_NODISCARD static auto CreatePipelines( FrameGraph &graph, const FGPipelineDescription &description ) -> Pipelines;

        auto AddText( const CanvasText &text ) -> void;
        auto AddQuad( const CompatibilityTextQuad &quad, const eastl::array<rhi::TextureHandle, 3> &textures, bool isLetters ) -> bool;
        auto AddScreenTexts( const scene::Camera *camera, rhi::Extent2D size, bool isFlipped ) -> void;

        auto Draw( RasterContext &context, const CompatibilityTargets &targets, const Pipelines &pipelines, eastl::span<const Batch> batches, bool isEncoded ) const -> void;

        MKT_NODISCARD auto GetFreeCount() const -> core::usize { return kMaxQuads - mQuads.size(); }

    private:
        SceneTexts mTexts{};

        // This frame's quads: the world's text, then the screen's.
        eastl::vector<CompatibilityTextQuad> mQuads{};
        eastl::vector<Batch> mBatches{};
        core::usize mWorldBatches{};

        FGBufferHandle mQuadBuffer{};
        Pipelines mWorldPipelines{};
        Pipelines mScreenPipelines{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_TEXT_MODULE_HH
