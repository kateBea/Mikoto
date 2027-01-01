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

#ifndef MIKOTO_GRAPHICS_INTERFACE_MODULE_HH
#define MIKOTO_GRAPHICS_INTERFACE_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/MeshRenderData.hh>
#include <Graphics/Modules/Gui/Canvas.hh>
#include <Graphics/Modules/Gui/CanvasStream.hh>
#include <Graphics/Modules/Gui/GameUiBinder.hh>
#include <Graphics/Modules/Gui/SceneTexts.hh>
#include <Graphics/Modules/Gui/WorldPainter.hh>

#include <Rhi/Types.hh>

#include <Ui/UiTypes.hh>

namespace mikoto::scene {
    class Camera;
    class TextComponent;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class TemporalModule;
    struct ViewFrame;
    class WaterSimulationModule;

    // =================================================
    // Text in the scene
    // =================================================

    /**
     * The scene's text components. Flat text in the world is drawn over the lit scene and its water,
     * behind what is in front of it, and into the copy of the scene the water shows; screen text after presentation, so exposure and effects leave it alone. Text with
     * depth is made of meshes instead ( scene::TextMeshSystem ).
     */
    class TextRenderModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Text" };

        explicit TextRenderModule( rhi::RenderResolution resolution );

        auto Prepare( const ViewFrame &frame, const TemporalModule &temporal ) -> void;

        /** Uploads the frame's text; before every pass that draws it. */
        auto RegisterUpload( FrameGraph &graph ) -> void;
        /** Text in the world, over the lit scene; after the water, which has depth. */
        auto RegisterWorldText( FrameGraph &graph ) -> void;
        /** The same text in the water's copy of the scene, so that it shows through the surface from below;
         * between WaterSimulationModule::RegisterSceneCopy and RegisterSurface. */
        auto RegisterTextBehindWater( FrameGraph &graph, const WaterSimulationModule &water ) -> void;
        auto RegisterScreenText( FrameGraph &graph ) -> void;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxQuads{ 65536 };
        static constexpr core::usize kMaxGraphTexts{ 1024 };

    private:
        // [Internal usage]
        MKT_NODISCARD auto HasText() const -> bool;

        auto Upload( TransferContext &context ) -> void;
        auto DrawWorldText( RasterContext &context, core::Blackboard &blackboard, FGTextureHandle color, FGTextureHandle depth ) const -> void;

        auto AddWorldText( TransferContext &context, const SceneText &item ) -> void;
        auto AddScreenText( TransferContext &context, const SceneText &item, const core::float4x4 &projection, bool isCard ) -> void;

        /** The text's record when its material has a graph. @return 1 + its index, or 0. */
        MKT_NODISCARD auto AddRecord( TransferContext &context, const scene::TextComponent &text, const core::float4x4 &clipToWorld ) -> core::u32;

        auto Draw( RasterContext &context, FGPipelineHandle pipeline, FGSamplerHandle sampler, core::u32 first, core::u32 count, bool isEncoded, core::u64 camera = 0 ) const -> void;

    private:
        const scene::World *mScene{};
        const scene::Camera *mCamera{};
        core::float4x4 mFilmShift{ 1.0f };

        // The frame's texts; world ones come first in the stream.
        SceneTexts mTexts{};
        CanvasStream mStream{ kMaxQuads };
        core::u32 mWorldQuads{};

        // Texts whose material has a graph, with the graphs' programs behind them.
        eastl::vector<CanvasTextRecord> mRecords{};
        MaterialGraphPayload mGraphPayload{};
        FGBufferHandle mRecordBuffer{};
        FGPipelineHandle mWorldPipeline{};

        bool mHasReportedCapacity{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };

    // =================================================
    // Interfaces as they were drawn
    // =================================================

    /**
     * Layers a view keeps for its screen documents. A filtered element takes one, one with a mask
     * image or a backdrop filter two; nested ones add up. A deeper document draws unfiltered.
     */
    inline constexpr core::u32 kGameUiLayers{ 4 };

    /** Images the filters work in: a blurred shadow under its element needs three. */
    inline constexpr core::u32 kGameUiScratchImages{ 3 };

    /** A list to draw this frame, where its pixels go and where its data was uploaded. */
    struct GameUiSource {
        const ui::UiDrawList *mList{};
        core::float4x4 mProjection{ 1.0f };

        core::float2 mPixelScale{ 1.0f }; /**< the image's pixels per list pixel */
        bool mPanel{};                   /**< in the world: tested against its depth, without layers */

        core::u32 mFirstDraw{};
        core::u32 mFirstFilter{};

        eastl::shared_ptr<ui::UiSavedLayer> mSavedLayer{}; /**< set when the list fills a texture */
    };

    /** What the replay draws into. The image and all the targets have the view's size. */
    struct GameUiTargets {
        FGTextureHandle mImage{};
        FGTextureHandle mDepth{};
        FGTextureHandle mClipMask{}; /**< how many clip shapes cover each pixel */
        FGTextureHandle mMaskImage{};
        eastl::array<FGTextureHandle, kGameUiLayers> mLayers{};
        eastl::array<FGTextureHandle, kGameUiScratchImages> mScratch{};
        bool mHasLayers{}; /**< false: no layers, mask image or scratch images */
    };

    /** Runs recorded UI lists inside one raster task: draws, clip masks, and the layers RmlUi stacks
     * and composites through filters. Render scopes open on demand and close when a target has to
     * be read; the context places the barriers ( FGTask::SwitchableTarget ).
     */
    class GameUiReplay final {
    public:
        explicit GameUiReplay( RasterContext &context, GameUiBinder &binder, const GameUiTargets &targets, core::uint2 size );

        GameUiReplay( const GameUiReplay & ) = delete;

        auto operator=( const GameUiReplay & ) -> GameUiReplay & = delete;

        auto Run( const GameUiSource &source ) -> void;

        /** Closes the last render scope. */
        auto Finish() -> void;

        ~GameUiReplay() = default;

    private:
        // [Internal types]

        // GameUiFilterParameters::mMode, as in base/GameUiFilter_Helpers.slang.
        enum class FilterMode : core::u32 {
            eColor,
            eBlur,
            eShadow,
            eMask,
        };

        // One rectangle of a target filled from another; see GameUiFilterParameters.
        struct FilterStep {
            FGTextureHandle mSource{};
            FGTextureHandle mTarget{};
            core::float4 mRectangle{};
            core::float4 mBounds{};

            core::float2 mScale{ 1.0f };
            core::float2 mOffset{};
            core::float2 mDirection{};
            core::f32 mSigma{};

            FilterMode mMode{ FilterMode::eColor };
            core::u32 mFilter{ ui::kUiInvalidIndex };
            core::u32 mClipLevel{};
            bool mBlend{};
        };

    private:
        // [Internal usage]
        auto Draw( const GameUiSource &source, core::u32 draw ) -> void;
        auto DrawClipShape( const ui::UiDrawCommand &command, core::u32 draw ) -> void;

        auto Composite( const GameUiSource &source, const ui::UiDrawCommand &command ) -> void;
        auto SaveTexture( const GameUiSource &source, const ui::UiDrawCommand &command ) -> void;

        auto ApplyFilter( const FilterStep &step ) -> void;

        auto OpenTarget( FGTextureHandle target, bool depth, rhi::LoadOp load, const rhi::Color &clear = rhi::kColorTransparent ) -> void;
        auto CloseTarget() -> void;

        /** Blurs a rectangle of an image into a scratch image, leaving both given ones as they are.
         * @return Where the result is. */
        MKT_NODISCARD auto Blur( FGTextureHandle source, FGTextureHandle keep, const core::float4 &rectangle, core::f32 sigma ) -> FGTextureHandle;

        MKT_NODISCARD auto ApplyShadow( FGTextureHandle source, const core::float4 &rectangle, const ui::UiFilter &filter, core::u32 filterIndex,
            const core::float2 &pixelScale ) -> FGTextureHandle;

        /** The image or a layer above it. */
        MKT_NODISCARD auto GetLayer( core::u32 layer ) const -> FGTextureHandle;

        /** A scratch image that is neither of these. */
        MKT_NODISCARD auto GetScratch( FGTextureHandle first, FGTextureHandle second = {} ) const -> FGTextureHandle;

        MKT_NODISCARD auto GetRectangle( const GameUiSource &source, const ui::UiDrawCommand &command ) const -> core::float4;

    private:
        RasterContext &mContext;
        GameUiBinder &mBinder;
        const GameUiTargets &mTargets;
        core::uint2 mSize{};

        // The open render scope.
        FGTextureHandle mTarget{};
        bool mOpen{};
        bool mOpenDepth{};

        core::u32 mLayer{};         // the top one; 0 is the image
        FGTextureHandle mClipMask{};// once it holds a shape
    };

    // =================================================
    // Interfaces of the game
    // =================================================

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
        auto Prepare( ui::UiTargetId target, const scene::World *world, const scene::Camera *camera ) -> void;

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
        // [Internal usage]
        auto GatherSources() -> void;
        auto AddSource( GameUiSource source ) -> void;
        auto AddScreen( const ui::UiDrawList &list ) -> void;
        auto CreateTargets( FrameGraph &graph, bool layers ) -> void;
        auto GatherFrame() -> void;

    private:
        GameUiTargets mTargets{};
        eastl::unique_ptr<GameUiBinder> mBinder{};

        ui::UiTargetId mTarget{ ui::kNoUiTarget };
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        const ui::UiDrawList *mBackground{};

        // This frame's sources, set by the upload: textures to fill, the world's panels, the screen.
        eastl::vector<GameUiSource> mSources{};
        GameUiFrame mFrame{};
        bool mReportedCapacity{};
        bool mReportedDepth{};

        core::uint2 mSize{};
    };

    // =================================================
    // Interfaces of the project
    // =================================================

    /** Draws canvases, sprites and text that games put in the world. */
    class GuiModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Interface" };

        explicit GuiModule( rhi::RenderResolution resolution );

        auto Prepare( const ViewFrame &frame ) -> void;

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

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_INTERFACE_MODULE_HH
