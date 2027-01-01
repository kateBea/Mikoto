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

#ifndef MIKOTO_RENDERER_GUI_CANVAS_STREAM_HH
#define MIKOTO_RENDERER_GUI_CANVAS_STREAM_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/MaterialGraphRuntime.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Gui/Canvas.hh>
#include <Renderer/Gui/CanvasSink.hh>
#include <Renderer/Gui/CanvasText.hh>
#include <Renderer/Text/Font.hh>

#include <Text/TextLayout.hh>
#include <Text/TextStyle.hh>

namespace mikoto::renderer {

    class RasterContext;
    class TransferContext;

    /** The curves of a glyph as the canvas shaders read them ( Text_Helpers.slang ). */
    struct GlyphRecord {
        core::float4 mBandTransform{};
        core::uint4 mBands{};

        core::u32 mCurves{};
        core::u32 mBandTexture{};
        core::u32 mStrokeCurves{};
        core::u32 mStrokeStart{};

        core::u32 mStrokeCount{};
        core::u32 mPadding[3]{};
    };

    /** What a text with a material graph needs beyond its quads ( Canvas_Helpers.slang ). */
    struct CanvasTextRecord {
        core::float4x4 mClipToWorld{ 1.0f };
        material::MaterialGraphBinding mGraph{};
    };

    /** A run of quads that one draw covers. */
    struct CanvasDraw {
        FGPipelineHandle mPipeline{};
        FGSamplerHandle mSampler{};
        core::u32 mFirst{};
        core::u32 mCount{};

        core::float2 mTargetSize{};
        bool mIsEncoded{ true }; /**< the target holds encoded colours; false for scene radiance */
        core::u64 mTexts{};     /**< address of the CanvasTextRecords */
        core::u64 mCamera{};    /**< address of the CameraData, for text in the scene ( MKT_CANVAS_IN_SCENE ) */
    };

    /**
     * Everything drawn as quads by the canvas shaders, in one ordered stream: shapes, sprites and text.
     * A module fills it in its upload pass and draws parts of it in its raster passes.
     *
     *   stream.CreateBuffers( graph, "Canvas" );
     *   stream.DeclareUpload( uploadTask );          // the task calls Begin, Add..., Upload
     *   stream.DeclareReads( rasterTask );           // the task calls Draw
     */
    class CanvasStream final {
    public:
        explicit CanvasStream( core::usize capacity );

        /** Registering. */
        auto CreateBuffers( FrameGraph &graph, eastl::string_view name ) -> void;
        auto DeclareUpload( FGTask &task ) const -> void;
        auto DeclareReads( FGTask &task ) const -> void;

        /** Blends straight alpha over a colour target, without depth. */
        MKT_NODISCARD static auto DescribePipeline( eastl::string_view name, rhi::Format colorFormat ) -> FGPipelineDescription;

        /** Filling, in the order things are drawn. */
        auto Begin() -> void;
        auto Add( const CanvasQuad &quad ) -> bool;

        /** Adds a rectangle of a flat space. @return The quad, to change further, or null when the stream is full. */
        auto AddRectangle( const core::float4x4 &transform, const CanvasRect &rectangle, const core::float4 &color ) -> CanvasQuad *;

        /** Adds a text's quads ( AddTextQuads ). */
        auto AddText( TransferContext &context, const CanvasText &text ) -> void;
        auto Upload( TransferContext &context ) -> void;

        auto Draw( RasterContext &context, const CanvasDraw &draw ) const -> void;

        /** A texture's index in this frame's descriptors, for CanvasQuad::mTexture. */
        MKT_NODISCARD auto ResolveTexture( TransferContext &context, const rhi::TextureHandle &texture ) -> core::u32;

        MKT_NODISCARD auto GetCount() const -> core::u32;
        MKT_NODISCARD auto GetFreeCount() const -> core::usize;

        /** Whether something was left out since Begin because the stream was full. */
        MKT_NODISCARD auto IsTruncated() const -> bool;

    private:
        // [Internal types]
        struct PageBinding {
            GlyphRecord mTextures{};
            ankerl::unordered_dense::map<core::u32, core::u32> mRecords{};// a glyph's first curve -> its record
        };

        // [Internal constants]
        static constexpr core::usize kMaxGlyphRecords{ 16384 };

    private:
        // [Internal usage]
        MKT_NODISCARD auto ResolveGlyph( TransferContext &context, const GlyphPage &page, const FontGlyph &glyph ) -> core::u32;

    private:
        core::usize mCapacity{};
        bool mIsTruncated{};

        eastl::vector<CanvasQuad> mQuads{};
        eastl::vector<GlyphRecord> mGlyphs{};

        // Descriptors belong to a frame, so these are found again after each Begin.
        ankerl::unordered_dense::map<const rhi::ITexture *, core::u32> mTextures{};
        ankerl::unordered_dense::map<const rhi::ITexture *, PageBinding> mPages{};

        FGBufferHandle mQuadBuffer{};
        FGBufferHandle mGlyphBuffer{};
    };

    /** Fills a stream while an upload pass records. */
    class CanvasStreamSink final : public ICanvasSink {
    public:
        explicit CanvasStreamSink( TransferContext &context, CanvasStream &stream );

        auto AddText( const CanvasText &text ) -> void override;
        auto AddQuad( const CanvasQuad &quad, const rhi::TextureHandle &picture ) -> bool override;

        MKT_NODISCARD auto GetFreeCount() const -> core::usize override;

    private:
        TransferContext &mContext;
        CanvasStream &mStream;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_GUI_CANVAS_STREAM_HH
