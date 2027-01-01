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

#ifndef MIKOTO_GRAPHICS_CANVAS_STREAM_HH
#define MIKOTO_GRAPHICS_CANVAS_STREAM_HH

#include <future>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FGDescriptions.hh>
#include <FrameGraph/FGTypes.hh>
#include <FrameGraph/FrameGraph.hh>
#include <FrameGraph/ShaderLibrary.hh>

#include <Graphics/Core/Renderer.hh>
#include <Graphics/Modules/Gui/Canvas.hh>
#include <Graphics/Modules/Gui/Font.hh>

#include <Material/MaterialGraphRuntime.hh>

#include <Rhi/Texture.hh>

#include <Text/TextLayout.hh>
#include <Text/TextStyle.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    struct CanvasFinger;
    class FGTask;
    class FrameGraph;
    class RasterContext;
    class TransferContext;
    enum class CanvasNavigation : core::u8;

    // =================================================
    // What the canvas is asked
    // =================================================

    /**
     * Routes pointer input in game-image UV coordinates to canvases.
     * @param scene Scene whose canvases receive the input.
     * @param camera Camera defining the displayed game image.
     * @param uv Pointer coordinates in the game image, excluding letterboxing.
     * @param down Whether the pointer button is currently held.
     * @param pressed Whether the pointer button was pressed this frame.
     * @param released Whether the pointer button was released this frame.
     * @param allowNewPress Whether a new press may acquire a canvas.
     * @returns True when a canvas consumes input.
     */
    auto UpdateCanvasInput( scene::World& scene, const scene::Camera& camera, core::float2 uv,
                            bool down, bool pressed, bool released, bool allowNewPress ) -> bool;

    /**
     * Lets fingers hold the sticks and buttons of overlay canvases that stand for a gamepad. Call it after
     * UpdateCanvasInput.
     * @param fingers Where they are in the game image, from 0 to 1.
     * @param hasTouchScreen Whether widgets that are only for touch screens show.
     * @returns What is held, or nothing when no canvas shows such widgets.
     */
    auto UpdateCanvasFingers( scene::World& scene, const scene::Camera& camera, eastl::span<const CanvasFinger> fingers, bool hasTouchScreen ) -> eastl::optional<platform::TouchGamepad>;

    /**
     * Releases pointer capture and focus on all scene canvases.
     * @param scene Scene whose canvases receive the input.
     */
    auto CancelCanvasInput( scene::World& scene ) -> void;

    /**
     * Routes keyboard navigation to an eligible scene canvas.
     * @param scene Scene whose canvases receive the input.
     * @param action Keyboard navigation action to route.
     * @returns True when a canvas consumes the action.
     */
    auto NavigateCanvasInput( scene::World& scene, CanvasNavigation action ) -> bool;

    // =================================================
    // Triangles of a frame
    // =================================================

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

    // =================================================
    // The same without bindless resources
    // =================================================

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

    // =================================================
    // Drawing them
    // =================================================

    /** Which part of a canvas a picture shows, and how large. */
    struct CanvasPicture {
        core::uint2 mSize{};          /**< of the picture, in pixels */
        core::float2 mRootSize{};     /**< of the canvas, in its own pixels ( Canvas::GetLayoutSize ) */
        core::float2 mOrigin{};       /**< the canvas's top left corner on the picture */
        core::f32 mScale{ 1.0f };     /**< picture pixels for one canvas pixel */

        core::float4 mSurroundings{ 0.0f, 0.0f, 0.0f, 1.0f };
        core::float4 mBackdrop{ 0.0f, 0.0f, 0.0f, 1.0f }; /**< behind the widgets */
    };

    /** Draws one canvas without a scene, for the editor: as a game shows it, sharp at any size. */
    class CanvasRenderer final : public IRenderer {
    public:
        explicit CanvasRenderer( eastl::string_view name );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        /** Draws the canvas now. Its first pictures wait for the shaders. */
        auto Render( const Canvas &canvas, const CanvasPicture &picture ) -> void;

        /** The last picture, in the top left corner of an image that can be larger. None before the first. */
        MKT_NODISCARD auto GetImage() const -> rhi::TextureHandle;
        MKT_NODISCARD auto GetImageSize() const -> core::uint2;

        /** Whether this graphics API draws canvases. */
        MKT_NODISCARD static auto IsSupported() -> bool;

        ~CanvasRenderer() override;

    private:
        // [Internal types]
        struct View;

    private:
        // [Internal usage]
        auto CreateView( const core::uint2 &size ) -> void;
        auto Upload( TransferContext &context, View &view ) -> void;
        auto Draw( RasterContext &context, const View &view ) const -> void;

    private:
        eastl::string mName{};
        core::u32 mGpuView{};

        const Canvas *mCanvas{}; /**< during Render only */
        CanvasPicture mPicture{};
        CanvasPainter mPainter{};

        eastl::unique_ptr<View> mView{};
        eastl::unique_ptr<View> mNextView{}; /**< until its shaders are ready */
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_CANVAS_STREAM_HH
