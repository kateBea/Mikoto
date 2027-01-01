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

#include <chrono>
#include <cstddef>
#include <exception>
#include <future>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <EASTL/vector.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FGTask.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/RenderContext.hh>
#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Gui/Canvas.hh>
#include <Graphics/Modules/Gui/CanvasStream.hh>

#include <Logging/Logger.hh>

#include <Scene/World.hh>

#include <Text/TextLayout.hh>
#include <Text/Utility.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;

    // =================================================
    // What the canvas is asked
    // =================================================

    auto CancelCanvasInput( scene::World& scene ) -> void {
        for ( auto [entity, component]: scene.GetRegistry().view<scene::CanvasComponent>().each() ) {
            component.GetCanvas().CancelPointer();
            component.GetCanvas().ClearFocus();
        }
    }

    auto UpdateCanvasInput( scene::World& scene, const scene::Camera& camera, core::float2 uv,
        bool down, bool pressed, bool released, bool allowNewPress ) -> bool {
        struct Item {
            Canvas* mCanvas;
            const scene::TransformComponent* mTransform;
            core::u64 mId;
        };
        eastl::vector<Item> items;

        for ( auto [entity, canvas, transform, tag]: scene.GetRegistry().view<scene::CanvasComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( tag.IsActive() ) {
                items.push_back( { &canvas.GetCanvas(), &transform, tag.GetGuid() } );
            }
            else {
                canvas.GetCanvas().CancelPointer();
                canvas.GetCanvas().ClearFocus();
            }
        }

        // Preserve an active drag first, then hit-test the frontmost visible canvases.
        eastl::sort( items.begin(), items.end(), []( const Item& a, const Item& b ) {
            if ( a.mCanvas->HasPointerCapture() != b.mCanvas->HasPointerCapture() ) {
                return a.mCanvas->HasPointerCapture();
            }

            if ( a.mCanvas->IsOverlay() != b.mCanvas->IsOverlay() ) {
                return a.mCanvas->IsOverlay();
            }

            if ( a.mCanvas->GetSortOrder() != b.mCanvas->GetSortOrder() ) {
                return a.mCanvas->GetSortOrder() > b.mCanvas->GetSortOrder();
            }

            return a.mId > b.mId;
        } );

        bool consumed{};

        for ( const auto& item: items ) {
            auto& canvas = *item.mCanvas;
            // Pointer capture survives leaving the game image. Hover must not
            // leak through an editor window covering an otherwise visible UI.
            if ( consumed || ( !allowNewPress && !canvas.HasPointerCapture() ) ) {
                canvas.CancelPointer();

                if ( pressed ) {
                    canvas.ClearFocus();
                }

                continue;
            }

            const auto [width, height]{ camera.GetViewPort() };
            const auto rootSize{ canvas.GetLayoutSize( { width, height } ) };
            core::float2 position = uv * rootSize;

            if ( !canvas.IsOverlay() ) {
                // Intersect the game-image ray with the canvas's local XY plane.
                const auto& view = canvas.GetCamera() ? *canvas.GetCamera() : camera;
                const auto model = item.mTransform->GetWorldTransform() * glm::scale( core::float4x4{ 1 }, core::float3{ canvas.GetWorldScale(), -canvas.GetWorldScale(), 1 } );
                const auto inverse = glm::inverse( view.GetViewProjection() * model );
                core::float4 nearPoint = inverse * core::float4{ uv.x * 2 - 1, 1 - uv.y * 2, 0, 1 };
                core::float4 farPoint = inverse * core::float4{ uv.x * 2 - 1, 1 - uv.y * 2, 1, 1 };
                nearPoint /= nearPoint.w;
                farPoint /= farPoint.w;
                const float dz = farPoint.z - nearPoint.z;
                const float t = dz != 0 ? -nearPoint.z / dz : -1;

                if ( t < 0 || t > 1 ) {
                    canvas.CancelPointer();
                    continue;
                }

                position = core::float2{ glm::mix( nearPoint, farPoint, t ) };
            }

            consumed = canvas.HandlePointer( position, down, pressed && allowNewPress, released, rootSize );
        }

        return consumed;
    }

    auto UpdateCanvasFingers( scene::World& scene, const scene::Camera& camera, const eastl::span<const CanvasFinger> fingers, const bool hasTouchScreen ) -> eastl::optional<platform::TouchGamepad> {
        platform::TouchGamepad gamepad{};
        bool hasControls{};
        eastl::vector<CanvasFinger> placed( fingers.begin(), fingers.end() );
        const auto [width, height]{ camera.GetViewPort() };

        for ( auto [entity, component, tag]: scene.GetRegistry().view<scene::CanvasComponent, scene::TagComponent>().each() ) {
            auto& canvas{ component.GetCanvas() };
            canvas.SetTouchShown( hasTouchScreen );

            if ( !tag.IsActive() || !canvas.IsOverlay() ) {
                continue;
            }

            const auto rootSize{ canvas.GetLayoutSize( { width, height } ) };

            for ( core::usize index{}; index < placed.size(); ++index ) {
                placed[index].mPosition = fingers[index].mPosition * rootSize;
            }

            hasControls |= canvas.HoldControls( placed, rootSize, gamepad );
        }

        return hasControls ? eastl::optional{ gamepad } : eastl::nullopt;
    }

    auto NavigateCanvasInput( scene::World& scene, CanvasNavigation action ) -> bool {
        struct Candidate {
            Canvas* mCanvas;
            core::u64 mId;
        };
        eastl::vector<Candidate> candidates;

        for ( auto [entity, component, tag]: scene.GetRegistry().view<scene::CanvasComponent, scene::TagComponent>().each() ) {
            auto& canvas{ component.GetCanvas() };

            if ( tag.IsActive() ) {
                candidates.push_back( { &canvas, tag.GetGuid() } );
            }
            else {
                canvas.ClearFocus();
            }
        }

        eastl::sort( candidates.begin(), candidates.end(), []( const Candidate& a, const Candidate& b ) {
            if ( a.mCanvas->HasFocus() != b.mCanvas->HasFocus() ) {
                return a.mCanvas->HasFocus();
            }

            if ( a.mCanvas->IsOverlay() != b.mCanvas->IsOverlay() ) {
                return a.mCanvas->IsOverlay();
            }

            if ( a.mCanvas->GetSortOrder() != b.mCanvas->GetSortOrder() ) {
                return a.mCanvas->GetSortOrder() > b.mCanvas->GetSortOrder();
            }

            return a.mId > b.mId;
        } );

        for ( const auto& candidate: candidates ) {
            if ( candidate.mCanvas->HandleNavigation( action ) ) {
                for ( const auto& other: candidates ) {
                    if ( other.mCanvas != candidate.mCanvas ) {
                        other.mCanvas->ClearFocus();
                    }
                }

                return true;
            }
        }

        return false;
    }

    // =================================================
    // Triangles of a frame
    // =================================================

    static constexpr u32 kVerticesPerQuad{ 6 };

    // Matches CanvasParameters in Canvas_Helpers.slang.
    struct CanvasParameters {
        u64 mQuads{};
        u64 mGlyphs{};
        u64 mTexts{};
        u64 mCamera{};
        u32 mSampler{};
        u32 mOffset{};
        float2 mTargetSize{};
        u32 mIsEncoded{};
        u32 mPadding{};
    };

    CanvasStream::CanvasStream( usize capacity )
        : mCapacity{ capacity } {
    }

    auto CanvasStream::CreateBuffers( FrameGraph &graph, eastl::string_view name ) -> void {
        const auto describe{ [name]( const char *part, usize count, usize size ) {
            return FGBufferDescription{}
                .SetName( string::Format( "{}_{}", name, part ) )
                .SetElementsSize( count, size )
                .SetHeapType( rhi::HeapType::eDeviceLocal )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest );
        } };

        mQuadBuffer = graph.Create( describe( "Quads", mCapacity, sizeof( CanvasQuad ) ) );
        mGlyphBuffer = graph.Create( describe( "Glyphs", kMaxGlyphRecords, sizeof( GlyphRecord ) ) );
    }

    auto CanvasStream::DeclareUpload( FGTask &task ) const -> void {
        task.CopyDestination( mQuadBuffer ).CopyDestination( mGlyphBuffer );
    }

    auto CanvasStream::DeclareReads( FGTask &task ) const -> void {
        task.Reads( FGPipelineStage::eVertexShader, mQuadBuffer )
            .Reads( FGPipelineStage::ePixelShader, mQuadBuffer )
            .Reads( FGPipelineStage::ePixelShader, mGlyphBuffer );
    }

    auto CanvasStream::DescribePipeline( eastl::string_view name, rhi::Format colorFormat ) -> FGPipelineDescription {
        return FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetBlendEnable( true )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( colorFormat )
            .PushShader( "Canvas_Vert.slang", FGStageType::eVertex )
            .PushShader( "Canvas_Frag.slang", FGStageType::ePixel );
    }

    auto CanvasStream::Begin() -> void {
        mQuads.clear();
        mGlyphs.clear();
        mTextures.clear();
        mPages.clear();
        mIsTruncated = false;
    }

    auto CanvasStream::Add( const CanvasQuad &quad ) -> bool {
        if ( mQuads.size() >= mCapacity ) {
            mIsTruncated = true;
            return false;
        }

        mQuads.push_back( quad );
        return true;
    }

    auto CanvasStream::AddRectangle( const float4x4 &transform, const CanvasRect &rectangle, const float4 &color ) -> CanvasQuad * {
        return Add( MakeCanvasRectangle( transform, rectangle, color ) ) ? &mQuads.back() : nullptr;
    }

    auto CanvasStream::AddText( TransferContext &context, const CanvasText &text ) -> void {
        MKT_BEGIN_PROFILER();

        AddTextQuads( text, [this, &context]( CanvasQuad &quad, const GlyphPage &page, const FontGlyph &glyph ) {
            if ( mQuads.size() >= mCapacity ) {
                mIsTruncated = true;
                return false;
            }

            if ( glyph.mImageType == GlyphImageType::eColor ) {
                quad.mTexture = ResolveTexture( context, page.mColor );
            }
            else {
                quad.mGlyph = ResolveGlyph( context, page, glyph );
            }

            return Add( quad );
        } );
    }

    auto CanvasStream::ResolveTexture( TransferContext &context, const rhi::TextureHandle &texture ) -> u32 {
        const auto [entry, isNew]{ mTextures.try_emplace( texture.GetPtr(), 0u ) };

        if ( isNew ) {
            entry->second = context.GetExternalSRV( texture );
        }

        return entry->second;
    }

    auto CanvasStream::ResolveGlyph( TransferContext &context, const GlyphPage &page, const FontGlyph &glyph ) -> u32 {
        const auto [entry, isNewPage]{ mPages.try_emplace( page.mCurves.GetPtr() ) };
        auto &binding{ entry->second };

        if ( isNewPage ) {
            binding.mTextures.mCurves = context.GetExternalSRV( page.mCurves );
            binding.mTextures.mBandTexture = context.GetExternalSRV( page.mBands );
            binding.mTextures.mStrokeCurves = context.GetExternalSRV( page.mStrokeCurves );
        }

        const auto [record, isNewGlyph]{ binding.mRecords.try_emplace( glyph.mStrokeStart, static_cast<u32>( mGlyphs.size() ) ) };

        if ( !isNewGlyph ) {
            return record->second;
        }

        if ( mGlyphs.size() >= kMaxGlyphRecords ) {
            // More different letters than one frame shows: repeat one rather than read past the buffer.
            mIsTruncated = true;
            record->second = 0;
            return 0;
        }

        auto value{ binding.mTextures };
        value.mBandTransform = glyph.mBandTransform;
        value.mBands = glyph.mBands;
        value.mStrokeStart = glyph.mStrokeStart;
        value.mStrokeCount = glyph.mStrokeCount;
        mGlyphs.push_back( value );
        return record->second;
    }

    auto CanvasStream::Upload( TransferContext &context ) -> void {
        if ( !mQuads.empty() ) {
            context.UploadArray( mQuadBuffer, 0, mQuads );
        }

        if ( !mGlyphs.empty() ) {
            context.UploadArray( mGlyphBuffer, 0, mGlyphs );
        }
    }

    auto CanvasStream::Draw( RasterContext &context, const CanvasDraw &draw ) const -> void {
        if ( draw.mCount == 0 ) {
            return;
        }

        context.Bind( draw.mPipeline );
        context.SetParameters( CanvasParameters{
            .mQuads = context.GetAddress( mQuadBuffer ),
            .mGlyphs = context.GetAddress( mGlyphBuffer ),
            .mTexts = draw.mTexts,
            .mCamera = draw.mCamera,
            .mSampler = context.GetSampler( draw.mSampler ),
            .mOffset = draw.mFirst,
            .mTargetSize = draw.mTargetSize,
            .mIsEncoded = draw.mIsEncoded ? 1u : 0u,
        } );
        context.Draw( kVerticesPerQuad, draw.mCount );
    }

    auto CanvasStream::GetCount() const -> u32 {
        return static_cast<u32>( mQuads.size() );
    }

    auto CanvasStream::GetFreeCount() const -> usize {
        return mCapacity - mQuads.size();
    }

    auto CanvasStream::IsTruncated() const -> bool {
        return mIsTruncated;
    }

    CanvasStreamSink::CanvasStreamSink( TransferContext &context, CanvasStream &stream )
        : mContext{ context }, mStream{ stream } {
    }

    auto CanvasStreamSink::AddQuad( const CanvasQuad &quad, const rhi::TextureHandle &picture ) -> bool {
        auto complete{ quad };

        if ( picture ) {
            complete.mTexture = mStream.ResolveTexture( mContext, picture );
        }

        return mStream.Add( complete );
    }

    auto CanvasStreamSink::AddText( const CanvasText &text ) -> void {
        mStream.AddText( mContext, text );
    }

    auto CanvasStreamSink::GetFreeCount() const -> usize {
        return mStream.GetFreeCount();
    }

    // =================================================
    // The same without bindless resources
    // =================================================

    // Match CompatibilityCanvas.slang and CompatibilityCanvas_Frag.slang.
    static constexpr core::u32 kParameterSlot{};
    static constexpr core::u32 kPictureSlot{ 1 };
    static constexpr core::u32 kPictureSamplerSlot{ 2 };
    static constexpr eastl::array<core::u32, 3> kPageSlots{ 1, 3, 4 };
    static constexpr eastl::string_view kLettersMacro{ "MKT_COMPATIBILITY_LETTERS" };
    static constexpr core::cstr kVertexShader{ "../compatibility/slang/CompatibilityCanvas_Vert.slang" };
    static constexpr core::cstr kPixelShader{ "../compatibility/slang/CompatibilityCanvas_Frag.slang" };

    static constexpr core::usize kInitialQuads{ 1024 };

    struct alignas( 16 ) FixedCanvasParameters {
        core::float2 mTargetSize{};
        core::u32 mIsEncoded{};
        core::u32 mPadding{};
    };

    // CompatibilityCanvas_Vert.slang's inputs, in the order of its locations.
    struct QuadAttribute {
        rhi::Format mFormat{};
        core::u32 mOffset{};
    };

    static constexpr core::u32 kPositionSize{ sizeof( core::float4 ) };
    static constexpr eastl::array kQuadAttributes{
        QuadAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mPositions ) },
        QuadAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mPositions ) + kPositionSize },
        QuadAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mPositions ) + 2 * kPositionSize },
        QuadAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mPositions ) + 3 * kPositionSize },
        QuadAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mColor ) },
        QuadAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mUV ) },
        QuadAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mSize ) },// and the rounding and stroke after it
        QuadAttribute{ rhi::Format::eRGBA32_UINT, offsetof( CanvasQuad, mTexture ) },// and the kind, blur and glyph after it
        QuadAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( FixedCanvasQuad, mBandTransform ) },
        QuadAttribute{ rhi::Format::eRGBA32_UINT, offsetof( FixedCanvasQuad, mBands ) },
        QuadAttribute{ rhi::Format::eRG32_UINT, offsetof( FixedCanvasQuad, mStrokeStart ) },
    };

    // The shader reads these as whole vectors.
    static_assert( offsetof( FixedCanvasQuad, mQuad ) == 0 );
    static_assert( offsetof( CanvasQuad, mStroke ) == offsetof( CanvasQuad, mSize ) + 3 * sizeof( core::f32 ) );
    static_assert( offsetof( CanvasQuad, mGlyph ) == offsetof( CanvasQuad, mTexture ) + 3 * sizeof( core::u32 ) );

    FixedCanvasStream::FixedCanvasStream( const core::usize capacity )
        : mCapacity{ capacity } {
    }

    auto FixedCanvasStream::DescribePipeline( const eastl::string_view name, const rhi::Format format ) -> FGPipelineDescription {
        auto description{ FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetBlendEnable( true )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( format )
            .PushShader( kVertexShader, FGStageType::eVertex )
            .PushShader( kPixelShader, FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kParameterSlot ) )
            .AddVertexStream( rhi::VertexBindingDescription{}
                .SetBinding( 0 )
                .SetStride( sizeof( FixedCanvasQuad ) )
                .SetInputRate( rhi::InputRate::ePerInstance ) ) };

        for ( core::u32 location{}; location < kQuadAttributes.size(); ++location ) {
            description.AddVertexAttribute( rhi::VertexAttributeDescription{}
                .SetName( "TEXCOORD" )
                .SetLocation( location )
                .SetBinding( 0 )
                .SetFormat( kQuadAttributes[location].mFormat )
                .SetOffset( kQuadAttributes[location].mOffset ) );
        }

        return description;
    }

    auto FixedCanvasStream::GetLetterStages() -> eastl::vector<ShaderStageRequest> {
        const eastl::vector<shaders::ShaderMacro> macros{ { .mName = eastl::string{ kLettersMacro } } };

        return {
            { .mUri = kVertexShader, .mStage = rhi::ShaderType::eVertex, .mMacros = macros },
            { .mUri = kPixelShader, .mStage = rhi::ShaderType::ePixel, .mMacros = macros },
        };
    }

    auto FixedCanvasStream::CreatePipelines( FrameGraph &graph, const FGPipelineDescription &description ) -> FixedCanvasPipelines {
        auto letters{ description };
        letters.SetName( description.mName + "Letters" ).AddMacro( kLettersMacro );

        for ( const auto slot: kPageSlots ) {
            letters.AddBinding( rhi::BindingLayoutItem::TextureSRV( slot ) );
        }

        auto pictures{ description };
        pictures.SetName( description.mName + "Pictures" )
            .AddBinding( rhi::BindingLayoutItem::TextureSRV( kPictureSlot ) )
            .AddBinding( rhi::BindingLayoutItem::Sampler( kPictureSamplerSlot ) );

        return FixedCanvasPipelines{
            .mLetters = graph.Create( letters ),
            .mPictures = graph.Create( pictures ),
        };
    }

    auto FixedCanvasStream::Register( FrameGraph &graph, const eastl::string_view name, const eastl::string_view group ) -> void {
        mUploadPass = string::Format( "{}_Upload", name );
        mQuadBuffer = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_Quads", name ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Vertex | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( kInitialQuads * sizeof( FixedCanvasQuad ) ) );

        graph.AddTask( FGTask::Transfer( mUploadPass, group )
            .CopyDestination( mQuadBuffer )
            .Executes( [this]( TransferContext &context ) {
                context.UploadArray( mQuadBuffer, 0, mQuads );
            } ) );
    }

    auto FixedCanvasStream::DeclareReads( FGTask &task ) const -> void {
        task.VertexBuffer( mQuadBuffer );
    }

    auto FixedCanvasStream::Begin() -> void {
        mQuads.clear();
        mBatches.clear();
        mPartStart = 0;
    }

    auto FixedCanvasStream::AddQuad( const CanvasQuad &quad, const rhi::TextureHandle &picture ) -> bool {
        return Add( { .mQuad = quad }, { picture }, false );
    }

    auto FixedCanvasStream::AddText( const CanvasText &text ) -> void {
        MKT_BEGIN_PROFILER();

        AddTextQuads( text, [this]( const CanvasQuad &quad, const GlyphPage &page, const FontGlyph &glyph ) {
            if ( glyph.mImageType == GlyphImageType::eColor ) {
                return AddQuad( quad, page.mColor );
            }

            return Add( FixedCanvasQuad{
                .mQuad = quad,
                .mBandTransform = glyph.mBandTransform,
                .mBands = glyph.mBands,
                .mStrokeStart = glyph.mStrokeStart,
                .mStrokeCount = glyph.mStrokeCount,
            }, { page.mCurves, page.mBands, page.mStrokeCurves }, true );
        } );
    }

    auto FixedCanvasStream::Add( const FixedCanvasQuad &quad, const eastl::array<rhi::TextureHandle, 3> &textures, const bool isLetters ) -> bool {
        if ( mQuads.size() >= mCapacity ) {
            return false;
        }

        // Parts are drawn in different passes, so a batch never spans two.
        const bool isFirst{ mBatches.size() == mPartStart };

        if ( isFirst || mBatches.back().mIsLetters != isLetters || mBatches.back().mTextures != textures ) {
            mBatches.push_back( {
                .mTextures = textures,
                .mFirst = static_cast<core::u32>( mQuads.size() ),
                .mIsLetters = isLetters,
            } );
        }

        ++mBatches.back().mCount;
        mQuads.push_back( quad );
        return true;
    }

    auto FixedCanvasStream::TakePart() -> FixedCanvasPart {
        const auto end{ static_cast<core::u32>( mBatches.size() ) };
        const FixedCanvasPart part{ .mFirstBatch = mPartStart, .mBatchCount = end - mPartStart };
        mPartStart = end;
        return part;
    }

    auto FixedCanvasStream::Prepare( FrameGraph &graph ) -> void {
        if ( mQuads.empty() ) {
            graph.DisablePass( mUploadPass );
            return;
        }

        graph.PrepareResources( [this]( FGResourcePreparationContext &context, core::Blackboard & ) {
            ( void )context.EnsureBufferCapacity( mQuadBuffer, mQuads.size() * sizeof( FixedCanvasQuad ) );
        } );
        graph.EnablePass( mUploadPass );
    }

    auto FixedCanvasStream::Draw( RasterContext &context, const FixedCanvasDraw &draw ) const -> void {
        const FixedCanvasParameters parameters{
            .mTargetSize = draw.mTargetSize,
            .mIsEncoded = draw.mIsEncoded ? 1u : 0u,
        };

        for ( core::u32 index{}; index < draw.mPart.mBatchCount; ++index ) {
            const auto &batch{ mBatches[draw.mPart.mFirstBatch + index] };
            context.Bind( batch.mIsLetters ? draw.mPipelines.mLetters : draw.mPipelines.mPictures );
            context.BindConstants( kParameterSlot, parameters );

            if ( batch.mIsLetters ) {
                for ( core::usize page{}; page < kPageSlots.size(); ++page ) {
                    context.BindExternalTexture( kPageSlots[page], batch.mTextures[page] );
                }
            }
            else {
                context.BindSampler( kPictureSamplerSlot, draw.mSampler );

                if ( const auto &picture{ batch.mTextures.front() } ) {
                    context.BindExternalTexture( kPictureSlot, picture );
                }
                else {
                    context.BindTexture( kPictureSlot, draw.mFallback );
                }
            }

            context.BindVertexBuffer( mQuadBuffer, sizeof( FixedCanvasQuad ), 0, core::u64{ batch.mFirst } * sizeof( FixedCanvasQuad ) );
            context.Draw( kVerticesPerQuad, batch.mCount );
        }
    }

    auto FixedCanvasStream::GetFreeCount() const -> core::usize {
        return mCapacity - mQuads.size();
    }

    // =================================================
    // Drawing them
    // =================================================

    static constexpr usize kMostQuads{ 32768 };
    static constexpr auto kFormat{ rhi::Format::eRGBA8_UNORM };

    // The image grows in steps, so that it isn't made again for each pixel while a window is resized.
    static constexpr u32 kSizeStep{ 256 };

    struct CanvasRenderer::View {
        uint2 mSize{};
        CanvasStream mStream{ kMostQuads };

        FGTextureHandle mImage{};
        FGPipelineHandle mPipeline{};
        FGSamplerHandle mSampler{};
        bool mIsDrawn{};

        eastl::unique_ptr<FrameGraph> mGraph{};
        std::future<void> mCompilation{};// Last, so that it ends before the graph goes.
    };

    CanvasRenderer::CanvasRenderer( const eastl::string_view name )
        : mName{ name } {
    }

    CanvasRenderer::~CanvasRenderer() = default;

    auto CanvasRenderer::Initialize() -> void {
        mGpuView = RenderSystem::Get()->GetContext()->GetGpuProfiler().AddView( mName );
    }

    auto CanvasRenderer::Shutdown() -> void {
        mNextView.reset();
        mView.reset();
    }

    auto CanvasRenderer::IsSupported() -> bool {
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        return device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BindlessDescriptorTables );
    }

    auto CanvasRenderer::Render( const Canvas &canvas, const CanvasPicture &picture ) -> void {
        MKT_BEGIN_PROFILER();

        if ( picture.mSize.x == 0 || picture.mSize.y == 0 || !IsSupported() ) {
            return;
        }

        const auto size{ ( picture.mSize + kSizeStep - 1u ) / kSizeStep * kSizeStep };

        if ( const auto &newest{ mNextView ? mNextView : mView }; !newest || newest->mSize != size ) {
            CreateView( size );
        }

        if ( mNextView && mNextView->mCompilation.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready ) {
            auto view{ eastl::move( mNextView ) };

            try {
                view->mCompilation.get();
                mView = eastl::move( view );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Cannot draw the canvas: {}", error.what() );
            }
        }

        if ( !mView ) {
            return;
        }

        mCanvas = &canvas;
        mPicture = picture;
        mView->mGraph->Execute( RenderSystem::Get()->GetFrameIndex() );
        mView->mIsDrawn = true;
        mCanvas = nullptr;
    }

    auto CanvasRenderer::CreateView( const uint2 &size ) -> void {
        auto *system{ RenderSystem::GetPtr() };
        auto next{ eastl::make_unique<View>() };
        auto &view{ *next };
        view.mSize = size;
        view.mGraph = system->CreateFrameGraph();
        auto &graph{ *view.mGraph };
        graph.SetGpuProfiler( system->GetContext()->GetGpuProfiler(), mGpuView );

        view.mStream.CreateBuffers( graph, mName );
        view.mImage = graph.Create( FGTextureDescription{}
            .SetName( string::Format( "{}_Image", mName ) )
            .SetWidth( size.x )
            .SetHeight( size.y )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetFormat( kFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        view.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( string::Format( "{}_Sampler", mName ) )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
        view.mPipeline = graph.Create( CanvasStream::DescribePipeline( string::Format( "{}_Pipeline", mName ), kFormat ) );

        auto upload{ FGTask::Transfer( string::Format( "{}_Upload", mName ) ) };
        view.mStream.DeclareUpload( upload );
        graph.AddTask( upload.Executes( [this, &view]( TransferContext &context ) {
            Upload( context, view );
        } ) );

        auto render{ FGTask::Raster( string::Format( "{}_Render", mName ) ) };
        view.mStream.DeclareReads( render );
        graph.AddTask( render.ColorAttachment( view.mImage ).Executes( [this, &view]( RasterContext &context ) {
            Draw( context, view );
        } ) );

        // Leaves the image ready for ImGui, which samples it outside the graph.
        graph.AddTask( FGTask::General( string::Format( "{}_Sampled", mName ) )
            .Reads( FGPipelineStage::ePixelShader, view.mImage )
            .Executes( []( GeneralContext & ) {
            } ) );

        // Compiling can take a while the first time. The picture from before stays until then.
        view.mCompilation = std::async( std::launch::async, [&graph] { graph.Compile(); } );
        mNextView = eastl::move( next );
    }

    auto CanvasRenderer::Upload( TransferContext &context, View &view ) -> void {
        view.mStream.Begin();

        if ( mCanvas ) {
            // Canvas pixels to pixels of the picture, and those to clip space.
            const auto placement{ glm::scale( glm::translate( float4x4{ 1.0f }, float3{ mPicture.mOrigin, 0.0f } ), float3{ mPicture.mScale, mPicture.mScale, 1.0f } ) };
            const auto projection{ text::ScreenTextProjection( static_cast<f32>( view.mSize.x ), static_cast<f32>( view.mSize.y ) ) * placement };
            view.mStream.AddRectangle( projection, { {}, mPicture.mRootSize }, mPicture.mBackdrop );
            CanvasStreamSink sink{ context, view.mStream };
            mPainter.Paint( sink, *mCanvas, projection, mPicture.mRootSize );
        }

        view.mStream.Upload( context );
    }

    auto CanvasRenderer::Draw( RasterContext &context, const View &view ) const -> void {
        const auto &surroundings{ mPicture.mSurroundings };
        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ static_cast<i32>( view.mSize.x ), static_cast<i32>( view.mSize.y ) } )
            .AddRenderTarget( view.mImage, rhi::Color{ surroundings.r, surroundings.g, surroundings.b, surroundings.a } ) );
        context.SetViewport( rhi::ViewportState{}
            .AddViewportAndScissorRect( rhi::Viewport( static_cast<f32>( view.mSize.x ), static_cast<f32>( view.mSize.y ) ) ) );

        view.mStream.Draw( context, {
            .mPipeline = view.mPipeline,
            .mSampler = view.mSampler,
            .mCount = view.mStream.GetCount(),
            .mTargetSize = float2{ view.mSize },
        } );
        context.EndRender();
    }

    auto CanvasRenderer::GetImage() const -> rhi::TextureHandle {
        return mView && mView->mIsDrawn ? mView->mGraph->GetTexture( mView->mImage ) : rhi::TextureHandle{};
    }

    auto CanvasRenderer::GetImageSize() const -> uint2 {
        return mView ? mView->mSize : uint2{};
    }

}// namespace mikoto::graphics
