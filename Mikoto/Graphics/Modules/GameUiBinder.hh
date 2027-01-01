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

#ifndef MIKOTO_GRAPHICS_GAME_UI_BINDER_HH
#define MIKOTO_GRAPHICS_GAME_UI_BINDER_HH

#include <EASTL/array.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FGDescriptions.hh>
#include <FrameGraph/FGTypes.hh>

#include <Rhi/Texture.hh>

#include <Ui/UiTypes.hh>

namespace mikoto::graphics {

    class FGTask;
    class FrameGraph;
    class RasterContext;
    class TransferContext;

    // =================================================
    // What both binders share
    // =================================================

    /** The view's final image, and the layers composited onto it. */
    inline constexpr rhi::Format kGameUiImageFormat{ rhi::Format::eBGRA8_UNORM };

    /** One draw as the shaders read it; mirrored by base/GameUi_Helpers.slang. */
    struct GameUiDrawRecord {
        static constexpr core::u32 kNone{ 0xFFFFFFFFu };

        core::float4x4 mProjection{ 1.0f }; /**< the target's pixels to clip space */
        core::float4x4 mTransform{ 1.0f };  /**< the element's transform, in the target's pixels */
        core::float4 mTranslation{};        /**< xy: pixels */

        core::float4 mClip{}; /**< min x, min y, max x, max y in the target's pixels */

        // Indices and vertices.
        core::u32 mFirstIndex{};
        core::u32 mFirstVertex{};

        // Fill.
        core::u32 mTexture{ kNone }; /**< into GameUiFrame::mTextures; the shader gets a descriptor's index */
        core::u32 mTextureFlags{};   /**< ui::kUiTexture* bits */
        core::u32 mGradient{ kNone }; /**< into GameUiFrame::mGradients */

        core::u32 mIndexCount{};
        core::u32 mClipLevel{}; /**< clip-mask shapes that must cover a pixel; for a shape, what it adds */
        core::u32 mPadding{};
    };

    /** What the lists of a frame draw, one behind the other. */
    struct GameUiFrame {
        eastl::vector<const ui::UiDrawList *> mLists{}; /**< whose vertices and indices follow each other, in this order */
        eastl::vector<GameUiDrawRecord> mRecords{};
        eastl::vector<ui::UiGradient> mGradients{};
        eastl::vector<ui::UiFilter> mFilters{};
        eastl::vector<rhi::TextureHandle> mTextures{};

        auto Clear() -> void;
    };

    /** What one step of the filter shader reads; mirrored by base/GameUiFilter_Helpers.slang. The binder fills in where things are. */
    struct GameUiFilterParameters {
        core::float4 mRectangle{}; /**< of the target: min x, min y, max x, max y in pixels */
        core::float4 mBounds{};    /**< of the source, which may be read */
        core::float2 mScale{ 1.0f }; /**< a source pixel is a target pixel by the scale, plus the offset */
        core::float2 mOffset{};
        core::float2 mTargetSize{};
        core::float2 mDirection{};
        SPointer mFilters{};
        core::u32 mFilter{ ui::kUiInvalidIndex }; /**< into GameUiFrame::mFilters */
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

    /** What a draw is made with. */
    enum class GameUiPipeline : core::u8 {
        ePanels,    /**< in the scene, behind what is in front of them */
        eLayers,
        eClipAdd,   /**< clip shapes count up */
        eClipErase,
        eFilter,
        eComposite,
        eCount,
    };

    /**
     * How the interface's data reaches the shaders: by addresses and tables of descriptors, or through vertex streams and a few slots
     * for each draw, where a graph has none ( FrameGraph::IsBindless ). GameUiReplay draws with either.
     */
    class GameUiBinder {
    public:
        // Per frame and view. A busy menu is a few thousand vertices; these leave a wide margin.
        static constexpr core::usize kMaxVertices{ 262144 };
        static constexpr core::usize kMaxIndices{ kMaxVertices * 3 };
        static constexpr core::usize kMaxDraws{ 16384 };
        static constexpr core::usize kMaxGradients{ 1024 };
        static constexpr core::usize kMaxFilters{ 1024 };

        MKT_NODISCARD static auto Create( const FrameGraph &graph ) -> eastl::unique_ptr<GameUiBinder>;

        virtual auto CreateBuffers( FrameGraph &graph ) -> void = 0;
        auto CreatePipelines( FrameGraph &graph ) -> void;

        virtual auto DeclareUpload( FGTask &task ) const -> void = 0;
        virtual auto DeclareReads( FGTask &task ) const -> void = 0;

        /** @param frame Has to last until it is drawn. */
        virtual auto Upload( TransferContext &context, const GameUiFrame &frame ) -> void = 0;

        /** Draws a record into the open target.
         * @param clipMask Empty before a shape was drawn into it. */
        virtual auto DrawTriangles( RasterContext &context, GameUiPipeline pipeline, core::u32 record, FGTextureHandle clipMask ) -> void = 0;

        /** Draws a step into the open target.
         * @param second The mask image, or the clip mask when compositing; empty for none. */
        virtual auto DrawFilter( RasterContext &context, GameUiPipeline pipeline, GameUiFilterParameters parameters, FGTextureHandle source, FGTextureHandle second ) -> void = 0;

        virtual ~GameUiBinder() = default;

    protected:
        // [Internal types]
        enum class ShaderKind : core::u8 {
            eDraw,
            eClipShape,
            eFilter,
        };

    protected:
        // [Internal usage]

        /** Adds shaders and what they read. */
        virtual auto Describe( FGPipelineDescription &description, ShaderKind kind ) const -> void = 0;

        auto CreateGeometryBuffers( FrameGraph &graph, rhi::BufferUsageFlags vertices, rhi::BufferUsageFlags indices ) -> void;
        auto UploadGeometry( TransferContext &context, const GameUiFrame &frame ) const -> void;

        MKT_NODISCARD auto GetPipeline( GameUiPipeline pipeline ) const -> FGPipelineHandle;

    protected:
        FGBufferHandle mVertices{};
        FGBufferHandle mIndices{};
        FGSamplerHandle mSampler{};

    private:
        eastl::array<FGPipelineHandle, static_cast<core::usize>( GameUiPipeline::eCount )> mPipelines{};
    };

    // =================================================
    // With tables of bindings
    // =================================================

    /** Shaders find everything by addresses and descriptor indices. */
    class GameUiTableBinder final : public GameUiBinder {
    public:
        auto CreateBuffers( FrameGraph &graph ) -> void override;
        auto DeclareUpload( FGTask &task ) const -> void override;
        auto DeclareReads( FGTask &task ) const -> void override;

        auto Upload( TransferContext &context, const GameUiFrame &frame ) -> void override;
        auto DrawTriangles( RasterContext &context, GameUiPipeline pipeline, core::u32 record, FGTextureHandle clipMask ) -> void override;
        auto DrawFilter( RasterContext &context, GameUiPipeline pipeline, GameUiFilterParameters parameters, FGTextureHandle source, FGTextureHandle second ) -> void override;

    private:
        // [Internal usage]
        auto Describe( FGPipelineDescription &description, ShaderKind kind ) const -> void override;

    private:
        const GameUiFrame *mFrame{};
        eastl::vector<GameUiDrawRecord> mRecords{};// with the indices of descriptors

        FGBufferHandle mDraws{};
        FGBufferHandle mGradients{};
        FGBufferHandle mFilters{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_GAME_UI_BINDER_HH
