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

#ifndef MIKOTO_RENDERER_GUI_FIXED_CANVAS_STREAM_HH
#define MIKOTO_RENDERER_GUI_FIXED_CANVAS_STREAM_HH

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Core/ShaderLibrary.hh>
#include <Renderer/Gui/CanvasSink.hh>

namespace mikoto::renderer {
    class FGTask;
    class FrameGraph;
    class RasterContext;

    /** One instance of CompatibilityCanvas_Vert.slang: a quad with the letter it shows. */
    struct FixedCanvasQuad {
        CanvasQuad mQuad{};

        // A letter's curves in its page.
        core::float4 mBandTransform{};
        core::uint4 mBands{};
        core::u32 mStrokeStart{};
        core::u32 mStrokeCount{};
        core::uint2 mPadding{};
    };

    /** The quads of one pass. */
    struct FixedCanvasPart {
        core::u32 mFirstBatch{};
        core::u32 mBatchCount{};
    };

    /** Letters read the curves of a page, everything else a picture. */
    struct FixedCanvasPipelines {
        FGPipelineHandle mLetters{};
        FGPipelineHandle mPictures{};
    };

    /** How a part is drawn. */
    struct FixedCanvasDraw {
        FixedCanvasPart mPart{};
        FixedCanvasPipelines mPipelines{};
        core::float2 mTargetSize{};
        bool mIsEncoded{ true }; /**< the target holds encoded colours; false for scene radiance */

        FGSamplerHandle mSampler{};
        FGTextureHandle mFallback{}; /**< a white texel, for shapes */
    };

    /**
     * What CanvasStream is for graphs without tables of descriptors ( FrameGraph::IsBindless ): quads are instances of a vertex
     * buffer, and a draw covers those that follow each other with the same textures. Filled before the graph runs.
     *
     *   stream.Register( graph, "Canvas", kPassGroup );   // with a pass that uploads
     *   stream.DeclareReads( rasterTask );                // the task calls Draw
     *
     *   stream.Begin();                                   // each frame, with the quads of a pass between two calls of TakePart
     *   painter.PaintWorld( stream, world, camera );
     *   const auto world{ stream.TakePart() };
     *   stream.Prepare( graph );
     */
    class FixedCanvasStream final : public ICanvasSink {
    public:
        explicit FixedCanvasStream( core::usize capacity );

        /** Registering. */
        auto Register( FrameGraph &graph, eastl::string_view name, eastl::string_view group ) -> void;
        auto DeclareReads( FGTask &task ) const -> void;

        /** Blends straight alpha over a colour target, without depth. */
        MKT_NODISCARD static auto DescribePipeline( eastl::string_view name, rhi::Format format ) -> FGPipelineDescription;
        MKT_NODISCARD static auto CreatePipelines( FrameGraph &graph, const FGPipelineDescription &description ) -> FixedCanvasPipelines;

        /** The stages that letters have on their own, for games that bring their shaders along ( GameShaders.hh ). */
        MKT_NODISCARD static auto GetLetterStages() -> eastl::vector<ShaderStageRequest>;

        /** Filling. */
        auto Begin() -> void;
        auto AddText( const CanvasText &text ) -> void override;
        auto AddQuad( const CanvasQuad &quad, const rhi::TextureHandle &picture ) -> bool override;

        /** What was added since the last part. */
        MKT_NODISCARD auto TakePart() -> FixedCanvasPart;

        /** Makes room and wakes the upload, if there is anything. */
        auto Prepare( FrameGraph &graph ) -> void;

        auto Draw( RasterContext &context, const FixedCanvasDraw &draw ) const -> void;

        MKT_NODISCARD auto GetFreeCount() const -> core::usize override;

    private:
        // [Internal types]

        // Quads that follow each other with the same textures.
        struct Batch {
            eastl::array<rhi::TextureHandle, 3> mTextures{};// A page's curves, bands and stroke curves, or a picture.
            core::u32 mFirst{};
            core::u32 mCount{};
            bool mIsLetters{};
        };

    private:
        // [Internal usage]
        auto Add( const FixedCanvasQuad &quad, const eastl::array<rhi::TextureHandle, 3> &textures, bool isLetters ) -> bool;

    private:
        core::usize mCapacity{};
        eastl::vector<FixedCanvasQuad> mQuads{};
        eastl::vector<Batch> mBatches{};
        core::u32 mPartStart{};

        eastl::string mUploadPass{};
        FGBufferHandle mQuadBuffer{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_GUI_FIXED_CANVAS_STREAM_HH
