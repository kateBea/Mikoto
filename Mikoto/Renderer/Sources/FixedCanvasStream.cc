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

#include <cstddef>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphTask.hh>
#include <Renderer/Gui/FixedCanvasStream.hh>

namespace mikoto::renderer {
    // Match CompatibilityCanvas.slang and CompatibilityCanvas_Frag.slang.
    static constexpr core::u32 kParameterSlot{};
    static constexpr core::u32 kPictureSlot{ 1 };
    static constexpr core::u32 kPictureSamplerSlot{ 2 };
    static constexpr eastl::array<core::u32, 3> kPageSlots{ 1, 3, 4 };
    static constexpr eastl::string_view kLettersMacro{ "MKT_COMPATIBILITY_LETTERS" };
    static constexpr core::cstr kVertexShader{ "../compatibility/slang/CompatibilityCanvas_Vert.slang" };
    static constexpr core::cstr kPixelShader{ "../compatibility/slang/CompatibilityCanvas_Frag.slang" };

    static constexpr core::u32 kVerticesPerQuad{ 6 };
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
}// namespace mikoto::renderer
