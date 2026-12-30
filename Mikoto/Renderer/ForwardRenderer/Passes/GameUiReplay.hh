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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_GAME_UI_REPLAY_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_GAME_UI_REPLAY_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>

#include <Ui/UiTypes.hh>

namespace mikoto::renderer {

    /**
     * Layers a view keeps for its screen documents. A filtered element takes one, one with a mask
     * image or a backdrop filter two; nested ones add up. A deeper document draws unfiltered.
     */
    inline constexpr core::u32 kGameUiLayers{ 4 };

    /** Images the filters work in: a blurred shadow under its element needs three. */
    inline constexpr core::u32 kGameUiScratchImages{ 3 };

    /** What one step of the filter shader reads; mirrored by base/GameUiFilter_Helpers.slang. */
    struct GameUiFilterParameters {
        core::float4 mRectangle{}; /**< of the target: min x, min y, max x, max y in pixels */
        core::float4 mBounds{};    /**< of the source, which may be read */
        core::float2 mScale{ 1.0f }; /**< a source pixel is a target pixel by the scale, plus the offset */
        core::float2 mOffset{};
        core::float2 mTargetSize{};
        core::float2 mDirection{};
        SPointer mFilters{};
        core::u32 mFilter{ ui::kUiInvalidIndex };
        core::u32 mMode{}; /**< 0 copies */
        core::u32 mSource{};
        core::u32 mSecond{};
        core::u32 mSampler{};
        core::u32 mClipLevel{};
        core::f32 mSigma{};
        core::u32 mPadding{};
    };

    /** Corners of the rectangle that such a step draws. */
    inline constexpr core::u32 kGameUiFilterVertices{ 6 };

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

    /** What the replay draws with. The image and all the targets have the view's size. */
    struct GameUiResources {
        // Targets.
        FGTextureHandle mImage{};
        FGTextureHandle mDepth{};
        FGTextureHandle mClipMask{}; /**< how many clip shapes cover each pixel */
        FGTextureHandle mMaskImage{};
        eastl::array<FGTextureHandle, kGameUiLayers> mLayers{};
        eastl::array<FGTextureHandle, kGameUiScratchImages> mScratch{};
        bool mHasLayers{}; /**< false: no layers, mask image or scratch images */

        // Pipelines.
        FGPipelineHandle mPanelPipeline{};
        FGPipelineHandle mLayerPipeline{};
        FGPipelineHandle mClipAddPipeline{};
        FGPipelineHandle mClipErasePipeline{};
        FGPipelineHandle mFilterPipeline{};
        FGPipelineHandle mCompositePipeline{};

        // Uploaded lists.
        FGBufferHandle mVertices{};
        FGBufferHandle mIndices{};
        FGBufferHandle mDraws{};
        FGBufferHandle mGradients{};
        FGBufferHandle mFilters{};

        FGSamplerHandle mSampler{};
    };

    /** Runs recorded UI lists inside one raster task: draws, clip masks, and the layers RmlUi stacks
     * and composites through filters. Render scopes open on demand and close when a target has to
     * be read; the context places the barriers ( FGTask::SwitchableTarget ).
     */
    class GameUiReplay final {
    public:
        explicit GameUiReplay( RasterContext &context, const GameUiResources &resources, core::uint2 size );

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
        auto Draw( const GameUiSource &source, const ui::UiDrawCommand &command, core::u32 draw ) -> void;
        auto DrawClipShape( const ui::UiDrawCommand &command, core::u32 draw ) -> void;
        auto DrawTriangles( core::u32 draw, core::u32 indexCount ) -> void;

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
        const GameUiResources &mResources;
        core::uint2 mSize{};

        // The open render scope.
        FGTextureHandle mTarget{};
        bool mOpen{};
        bool mOpenDepth{};

        core::u32 mLayer{};      // the top one; 0 is the image
        core::u32 mClipMaskId{}; // its descriptor index while it can be sampled
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GAME_UI_REPLAY_HH
