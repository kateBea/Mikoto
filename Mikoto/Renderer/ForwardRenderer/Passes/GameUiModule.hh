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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_GAME_UI_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_GAME_UI_MODULE_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/GameUiReplay.hh>

#include <Ui/UiTypes.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {

    /** Draws game UI ( RmlUi documents, Ui module ) into a view's final image, after canvases and
     * screen text: first the world's panels, tested against the scene's depth, then the view's
     * screen documents over everything. The UI service records the draws; this uploads them and
     * GameUiReplay runs them in order: triangles clipped to a rectangle and to the clip mask,
     * textured or with a gradient, premultiplied over the image, and layers with their filters.
     */
    class GameUiModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Interface" };

        explicit GameUiModule( core::uint2 size );
        explicit GameUiModule( rhi::RenderResolution resolution );

        /** The view's screen documents ( ui::kNoUiTarget: none ), world and camera. Sizes the
         * screen target to the view and lays the UI out if nothing did this frame; main thread,
         * before Render. */
        auto SetView( ui::UiTargetId target, const scene::World *world, const scene::Camera *camera ) -> void;

        /** The same for a picture without a scene. The caller sizes the target and has it laid out.
         * @param background Drawn under the documents, such as a picture; null for none. It has to last until the graph ran. */
        auto SetTarget( ui::UiTargetId target, const ui::UiDrawList *background ) -> void;

        auto RegisterUploadPass( FrameGraph &graph ) -> void;

        /**
         * @param image What it draws into, of the module's size.
         * @param depth The scene's, which hides panels.
         * @param layers Whether the view has the images layers and filters draw in ( RequiresLayers ).
         */
        auto RegisterRenderPass( FrameGraph &graph, FGTextureHandle image, FGTextureHandle depth, bool layers ) -> void;

        /** Whether a view with these screen documents needs layers: once any document is open. */
        MKT_NODISCARD static auto RequiresLayers( ui::UiTargetId target ) -> bool;

    private:
        // [Internal types]

        // One draw as the shaders read it; mirrored by base/GameUi_Helpers.slang.
        struct DrawRecord {
            core::float4x4 mProjection{ 1.0f };// the target's pixels to clip space
            core::float4x4 mTransform{ 1.0f }; // the element's transform, in the target's pixels
            core::float4 mTranslation{};       // xy: pixels

            core::float4 mClip{};              // min x, min y, max x, max y in the target's pixels

            // Indices and vertices.
            core::u32 mFirstIndex{};
            core::u32 mFirstVertex{};

            // Fill.
            core::u32 mTexture{};     // bindless SRV; kNoTexture: untextured
            core::u32 mTextureFlags{};// ui::kUiTexture* bits
            core::u32 mGradient{};    // into the gradients; kNoGradient: none

            core::u32 mIndexCount{};
            core::u32 mClipLevel{};   // clip-mask shapes that must cover a pixel; for a shape, what it adds
            core::u32 mPadding{};
        };

        static constexpr core::u32 kNoTexture{ 0xFFFFFFFFu };
        static constexpr core::u32 kNoGradient{ 0xFFFFFFFFu };

        // Per frame and view. A busy menu is a few thousand vertices; these leave a wide margin.
        static constexpr core::usize kMaxVertices{ 262144 };
        static constexpr core::usize kMaxIndices{ kMaxVertices * 3 };
        static constexpr core::usize kMaxDraws{ 16384 };
        static constexpr core::usize kMaxGradients{ 1024 };
        static constexpr core::usize kMaxFilters{ 1024 };

    private:
        // [Internal usage]
        auto GatherSources() -> void;
        auto AddSource( GameUiSource source ) -> void;
        auto AddScreen( const ui::UiDrawList &list ) -> void;
        auto CreateTargets( FrameGraph &graph, bool layers ) -> void;
        auto CreatePipelines( FrameGraph &graph ) -> void;
        auto Upload( TransferContext &ctx ) -> void;

    private:
        GameUiResources mResources{};

        ui::UiTargetId mTarget{ ui::kNoUiTarget };
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        const ui::UiDrawList *mBackground{};

        // This frame's sources, set by the upload: textures to fill, the world's panels, the screen.
        eastl::vector<GameUiSource> mSources{};
        eastl::vector<DrawRecord> mRecords{};
        bool mReportedCapacity{};
        bool mReportedDepth{};

        core::uint2 mSize{};
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GAME_UI_MODULE_HH
