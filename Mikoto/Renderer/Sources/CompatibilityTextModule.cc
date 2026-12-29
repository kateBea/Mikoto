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

#include <glm/gtc/matrix_transform.hpp>

#include <Core/Profiler.hh>

#include <Scene/Component.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphTask.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityTextModule.hh>

namespace mikoto::renderer {
    // Match CompatibilityText.slang and CompatibilityText_Frag.slang.
    static constexpr core::u32 kParameterSlot{};
    static constexpr core::u32 kPictureSlot{ 1 };
    static constexpr core::u32 kPictureSamplerSlot{ 2 };
    static constexpr eastl::array<core::u32, 3> kPageSlots{ 1, 3, 4 };
    static constexpr eastl::string_view kLettersMacro{ "MKT_COMPATIBILITY_LETTERS" };

    static constexpr core::u32 kVerticesPerQuad{ 6 };
    static constexpr core::usize kInitialQuads{ 1024 };

    struct alignas( 16 ) CompatibilityTextParameters {
        core::float2 mTargetSize{};
        core::u32 mIsEncoded{};
        core::u32 mPadding{};
    };

    // CompatibilityText_Vert.slang's inputs, in the order of its locations.
    struct TextAttribute {
        rhi::Format mFormat{};
        core::u32 mOffset{};
    };

    static constexpr core::u32 kPositionSize{ sizeof( core::float4 ) };
    static constexpr eastl::array kTextAttributes{
        TextAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mPositions ) },
        TextAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mPositions ) + kPositionSize },
        TextAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mPositions ) + 2 * kPositionSize },
        TextAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mPositions ) + 3 * kPositionSize },
        TextAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mColor ) },
        TextAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mUV ) },
        TextAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CanvasQuad, mSize ) },// and the rounding and stroke after it
        TextAttribute{ rhi::Format::eRGBA32_UINT, offsetof( CanvasQuad, mTexture ) },// and the kind, blur and glyph after it
        TextAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CompatibilityTextQuad, mBandTransform ) },
        TextAttribute{ rhi::Format::eRGBA32_UINT, offsetof( CompatibilityTextQuad, mBands ) },
        TextAttribute{ rhi::Format::eRG32_UINT, offsetof( CompatibilityTextQuad, mStrokeStart ) },
    };

    // The shader reads these as whole vectors.
    static_assert( offsetof( CompatibilityTextQuad, mQuad ) == 0 );
    static_assert( offsetof( CanvasQuad, mStroke ) == offsetof( CanvasQuad, mSize ) + 3 * sizeof( core::f32 ) );
    static_assert( offsetof( CanvasQuad, mGlyph ) == offsetof( CanvasQuad, mTexture ) + 3 * sizeof( core::u32 ) );

    MKT_NODISCARD static auto DescribeTextPipeline( eastl::string_view name, rhi::Format format ) -> FGPipelineDescription {
        auto description{ FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetBlendEnable( true )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( format )
            .PushShader( "../compatibility/slang/CompatibilityText_Vert.slang", FGStageType::eVertex )
            .PushShader( "../compatibility/slang/CompatibilityText_Frag.slang", FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kParameterSlot ) )
            .AddVertexStream( rhi::VertexBindingDescription{}
                .SetBinding( 0 )
                .SetStride( sizeof( CompatibilityTextQuad ) )
                .SetInputRate( rhi::InputRate::ePerInstance ) ) };

        for ( core::u32 location{}; location < kTextAttributes.size(); ++location ) {
            description.AddVertexAttribute( rhi::VertexAttributeDescription{}
                .SetName( "TEXCOORD" )
                .SetLocation( location )
                .SetBinding( 0 )
                .SetFormat( kTextAttributes[location].mFormat )
                .SetOffset( kTextAttributes[location].mOffset ) );
        }

        return description;
    }

    auto CompatibilityTextModule::CreatePipelines( FrameGraph &graph, const FGPipelineDescription &description ) -> Pipelines {
        auto letters{ description };
        letters.SetName( description.mName + "Letters" ).AddMacro( kLettersMacro );

        for ( const auto slot: kPageSlots ) {
            letters.AddBinding( rhi::BindingLayoutItem::TextureSRV( slot ) );
        }

        auto pictures{ description };
        pictures.SetName( description.mName + "Pictures" )
            .AddBinding( rhi::BindingLayoutItem::TextureSRV( kPictureSlot ) )
            .AddBinding( rhi::BindingLayoutItem::Sampler( kPictureSamplerSlot ) );

        return Pipelines{
            .mLetters = graph.Create( letters ),
            .mPictures = graph.Create( pictures ),
        };
    }

    auto CompatibilityTextModule::Register( FrameGraph &graph, const CompatibilityTargets & ) -> void {
        MKT_BEGIN_PROFILER();

        mWorldPipelines = CreatePipelines( graph, DescribeTextPipeline( "Compatibility.WorldText", kCompatibilitySceneFormat )
            .SetDepthTest( true )
            .SetDepthFormat( kCompatibilityDepthFormat ) );
        mScreenPipelines = CreatePipelines( graph, DescribeTextPipeline( "Compatibility.ScreenText", kCompatibilityOutputFormat ) );

        mQuadBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Compatibility.TextQuads" )
            .SetUsage( rhi::BufferUsageFlagsBits::Vertex | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( kInitialQuads * sizeof( CompatibilityTextQuad ) ) );

        graph.AddTask( FGTask::Transfer( kUploadPass, kPassGroup )
            .CopyDestination( mQuadBuffer )
            .Executes( [this]( TransferContext &context ) {
                context.UploadArray( mQuadBuffer, 0, mQuads );
            } ) );
    }

    auto CompatibilityTextModule::RegisterScreenText( FrameGraph &graph, const CompatibilityTargets &targets, FGTextureHandle display ) -> void {
        auto task{ FGTask::Raster( kScreenPass, kPassGroup ) };
        DeclareReads( task );

        graph.AddTask( task
            .Reads( targets.mFallback )
            .ColorAttachment( display )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                const auto &size{ targets.mSize };
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( size.mWidth ), core::as<core::i32>( size.mHeight ) } )
                    .AddRenderTarget( display, rhi::kColorBlack, rhi::LoadOp::eLoad ) );
                context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport{ core::as<core::f32>( size.mWidth ), core::as<core::f32>( size.mHeight ) } ) );
                Draw( context, targets, mScreenPipelines, { mBatches.data() + mWorldBatches, mBatches.size() - mWorldBatches }, true );
                context.EndRender();
            } ) );
    }

    auto CompatibilityTextModule::DeclareReads( FGTask &task ) const -> void {
        task.VertexBuffer( mQuadBuffer );
    }

    auto CompatibilityTextModule::Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, rhi::Extent2D size, bool isFlipped ) -> void {
        MKT_BEGIN_PROFILER();

        mQuads.clear();
        mBatches.clear();
        mWorldBatches = 0;
        mTexts.Gather( world );

        for ( const auto &item: mTexts.GetTexts() ) {
            const auto viewProjection{ item.mText->IsWorldText() ? SceneTexts::GetViewProjection( item, camera ) : eastl::nullopt };

            if ( viewProjection ) {
                AddText( mTexts.PlaceInWorld( item, *viewProjection, GetFreeCount() ) );
            }
        }

        mWorldBatches = mBatches.size();
        AddScreenTexts( camera, size, isFlipped );

        if ( mQuads.empty() ) {
            graph.DisablePass( kUploadPass );
        }
        else {
            graph.PrepareResources( [this]( FGResourcePreparationContext &context, core::Blackboard & ) {
                ( void )context.EnsureBufferCapacity( mQuadBuffer, mQuads.size() * sizeof( CompatibilityTextQuad ) );
            } );
            graph.EnablePass( kUploadPass );
        }

        if ( mBatches.size() == mWorldBatches ) {
            graph.DisablePass( kScreenPass );
        }
        else {
            graph.EnablePass( kScreenPass );
        }
    }

    auto CompatibilityTextModule::AddScreenTexts( const scene::Camera *camera, rhi::Extent2D size, bool isFlipped ) -> void {
        auto projection{ SceneTexts::GetScreenProjection( camera, { size.mWidth, size.mHeight } ) };

        if ( isFlipped ) {
            projection = glm::scale( core::float4x4{ 1.0f }, core::float3{ 1.0f, -1.0f, 1.0f } ) * projection;
        }

        // Cards first, so one never covers another text.
        for ( const bool isCard: { true, false } ) {
            for ( const auto &item: mTexts.GetTexts() ) {
                if ( item.mText->IsWorldText() || ( isCard && !SceneTexts::HasCard( item ) ) ) {
                    continue;
                }

                const auto text{ mTexts.PlaceOnScreen( item, projection, GetFreeCount() ) };

                if ( text.mLayout->mGlyphs.empty() ) {
                    continue;
                }

                if ( isCard ) {
                    ( void )AddQuad( { .mQuad = SceneTexts::MakeCard( item, text ) }, {}, false );
                }
                else {
                    AddText( text );
                }
            }
        }
    }

    auto CompatibilityTextModule::AddText( const CanvasText &text ) -> void {
        AddTextQuads( text, [this]( const CanvasQuad &quad, const GlyphPage &page, const FontGlyph &glyph ) {
            if ( glyph.mImageType == GlyphImageType::eColor ) {
                return AddQuad( { .mQuad = quad }, { page.mColor }, false );
            }

            return AddQuad( CompatibilityTextQuad{
                .mQuad = quad,
                .mBandTransform = glyph.mBandTransform,
                .mBands = glyph.mBands,
                .mStrokeStart = glyph.mStrokeStart,
                .mStrokeCount = glyph.mStrokeCount,
            }, { page.mCurves, page.mBands, page.mStrokeCurves }, true );
        } );
    }

    auto CompatibilityTextModule::AddQuad( const CompatibilityTextQuad &quad, const eastl::array<rhi::TextureHandle, 3> &textures, bool isLetters ) -> bool {
        if ( mQuads.size() >= kMaxQuads ) {
            return false;
        }

        // World and screen texts are drawn in different passes, so a batch never spans both.
        const bool isFirst{ mBatches.size() == mWorldBatches };

        if ( isFirst || mBatches.back().mIsLetters != isLetters || mBatches.back().mTextures != textures ) {
            mBatches.push_back( {
                .mTextures = textures,
                .mFirst = core::as<core::u32>( mQuads.size() ),
                .mIsLetters = isLetters,
            } );
        }

        ++mBatches.back().mCount;
        mQuads.push_back( quad );
        return true;
    }

    auto CompatibilityTextModule::DrawWorldText( RasterContext &context, const CompatibilityTargets &targets ) const -> void {
        Draw( context, targets, mWorldPipelines, { mBatches.data(), mWorldBatches }, false );
    }

    auto CompatibilityTextModule::Draw( RasterContext &context, const CompatibilityTargets &targets, const Pipelines &pipelines,
        eastl::span<const Batch> batches, bool isEncoded ) const -> void {
        const CompatibilityTextParameters parameters{
            .mTargetSize = { targets.mSize.mWidth, targets.mSize.mHeight },
            .mIsEncoded = isEncoded ? 1u : 0u,
        };

        for ( const auto &batch: batches ) {
            context.Bind( batch.mIsLetters ? pipelines.mLetters : pipelines.mPictures );
            context.BindConstants( kParameterSlot, parameters );

            if ( batch.mIsLetters ) {
                for ( core::usize i{}; i < kPageSlots.size(); ++i ) {
                    context.BindExternalTexture( kPageSlots[i], batch.mTextures[i] );
                }
            }
            else {
                context.BindSampler( kPictureSamplerSlot, targets.mClampSampler );

                if ( const auto &picture{ batch.mTextures.front() } ) {
                    context.BindExternalTexture( kPictureSlot, picture );
                }
                else {
                    context.BindTexture( kPictureSlot, targets.mFallback );
                }
            }

            context.BindVertexBuffer( mQuadBuffer, sizeof( CompatibilityTextQuad ), 0, core::u64{ batch.mFirst } * sizeof( CompatibilityTextQuad ) );
            context.Draw( kVerticesPerQuad, batch.mCount );
        }
    }
}// namespace mikoto::renderer
