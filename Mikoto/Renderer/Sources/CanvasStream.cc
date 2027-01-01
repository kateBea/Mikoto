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

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Gui/CanvasStream.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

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
}// namespace mikoto::renderer
