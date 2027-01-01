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

#include <Renderer/CompatibilityRenderer/Passes/CompatibilityGameUiBinder.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphTask.hh>

namespace mikoto::renderer {

    using namespace core;

    // Match CompatibilityGameUi.slang and CompatibilityGameUiFilter.slang.
    static constexpr u32 kParameterSlot{};
    static constexpr u32 kPictureSlot{ 1 };
    static constexpr u32 kSamplerSlot{ 2 };
    static constexpr u32 kClipMaskSlot{ 3 };// a filter's second picture

    struct alignas( 16 ) CompatibilityGameUiParameters {
        GameUiDrawRecord mDraw{};
        ui::UiGradient mGradient{};
    };

    struct alignas( 16 ) CompatibilityGameUiFilterParameters {
        float4 mRectangle{};
        float4 mBounds{};
        float2 mScale{ 1.0f };
        float2 mOffset{};
        float2 mTargetSize{};
        float2 mDirection{};
        ui::UiFilter mFilter{};
        u32 mHasFilter{};
        u32 mMode{};
        u32 mClipLevel{};
        f32 mSigma{};
    };

    auto CompatibilityGameUiBinder::CreateBuffers( FrameGraph &graph ) -> void {
        CreateGeometryBuffers( graph, rhi::BufferUsageFlagsBits::Vertex, rhi::BufferUsageFlagsBits::Index );

        mFallback = graph.Create( FGTextureDescription{}
            .SetName( "GameUi_Fallback" )
            .SetWidth( 1 )
            .SetHeight( 1 )
            .SetFormat( rhi::Format::eRGBA8_UNORM )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );
    }

    auto CompatibilityGameUiBinder::DeclareUpload( FGTask &task ) const -> void {
        task.CopyDestination( mVertices ).CopyDestination( mIndices ).CopyDestination( mFallback );
    }

    auto CompatibilityGameUiBinder::DeclareReads( FGTask &task ) const -> void {
        task.VertexBuffer( mVertices ).IndexBuffer( mIndices ).Reads( mFallback );
    }

    auto CompatibilityGameUiBinder::Describe( FGPipelineDescription &description, const ShaderKind kind ) const -> void {
        description.SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kParameterSlot ) );

        if ( kind != ShaderKind::eClipShape ) {
            description.AddBinding( rhi::BindingLayoutItem::TextureSRV( kPictureSlot ) )
                .AddBinding( rhi::BindingLayoutItem::Sampler( kSamplerSlot ) )
                .AddBinding( rhi::BindingLayoutItem::TextureSRV( kClipMaskSlot ) );
        }

        if ( kind == ShaderKind::eFilter ) {
            description.PushShader( "../compatibility/slang/CompatibilityGameUiFilter_Vert.slang", FGStageType::eVertex )
                .PushShader( "../compatibility/slang/CompatibilityGameUiFilter_Frag.slang", FGStageType::ePixel );
            return;
        }

        description.PushShader( "../compatibility/slang/CompatibilityGameUi_Vert.slang", FGStageType::eVertex )
            .PushShader( kind == ShaderKind::eClipShape ? "../compatibility/slang/CompatibilityGameUiClip_Frag.slang"
                                                       : "../compatibility/slang/CompatibilityGameUi_Frag.slang", FGStageType::ePixel )
            .AddVertexStream( rhi::VertexBindingDescription{}
                .SetBinding( 0 )
                .SetStride( sizeof( ui::UiVertex ) )
                .SetInputRate( rhi::InputRate::ePerVertex ) )
            .AddVertexAttribute( rhi::VertexAttributeDescription{}
                .SetName( "TEXCOORD" )
                .SetLocation( 0 )
                .SetBinding( 0 )
                .SetFormat( rhi::Format::eRGBA32_FLOAT )
                .SetOffset( offsetof( ui::UiVertex, mPositionUv ) ) )
            .AddVertexAttribute( rhi::VertexAttributeDescription{}
                .SetName( "TEXCOORD" )
                .SetLocation( 1 )
                .SetBinding( 0 )
                .SetFormat( rhi::Format::eRGBA8_UNORM )
                .SetOffset( offsetof( ui::UiVertex, mColor ) ) );
    }

    auto CompatibilityGameUiBinder::Upload( TransferContext &context, const GameUiFrame &frame ) -> void {
        constexpr u32 kTransparent{};
        mFrame = &frame;
        UploadGeometry( context, frame );

        if ( !mHasFallback ) {
            context.UploadTexture( mFallback, &kTransparent, sizeof( kTransparent ) );
            mHasFallback = true;
        }
    }

    auto CompatibilityGameUiBinder::BindOptional( RasterContext &context, const u32 slot, const FGTextureHandle texture ) const -> void {
        context.BindTexture( slot, texture.mHandle ? texture : mFallback );
    }

    auto CompatibilityGameUiBinder::DrawTriangles( RasterContext &context, const GameUiPipeline pipeline, const u32 record, const FGTextureHandle clipMask ) -> void {
        const auto &draw{ mFrame->mRecords[record] };
        const bool isClipShape{ pipeline == GameUiPipeline::eClipAdd || pipeline == GameUiPipeline::eClipErase };

        context.Bind( GetPipeline( pipeline ) );
        context.BindConstants( kParameterSlot, CompatibilityGameUiParameters{
            .mDraw = draw,
            .mGradient = draw.mGradient == GameUiDrawRecord::kNone ? ui::UiGradient{} : mFrame->mGradients[draw.mGradient],
        } );

        if ( !isClipShape ) {
            context.BindSampler( kSamplerSlot, mSampler );
            BindOptional( context, kClipMaskSlot, clipMask );

            if ( draw.mTexture == GameUiDrawRecord::kNone ) {
                context.BindTexture( kPictureSlot, mFallback );
            }
            else {
                context.BindExternalTexture( kPictureSlot, mFrame->mTextures[draw.mTexture] );
            }
        }

        context.BindVertexBuffer( mVertices, sizeof( ui::UiVertex ) );
        context.BindIndexBuffer( mIndices );
        context.DrawIndexed( draw.mIndexCount, 1, draw.mFirstIndex, static_cast<i32>( draw.mFirstVertex ) );
    }

    auto CompatibilityGameUiBinder::DrawFilter( RasterContext &context, const GameUiPipeline pipeline, const GameUiFilterParameters parameters,
        const FGTextureHandle source, const FGTextureHandle second ) -> void {
        const bool hasFilter{ parameters.mFilter != ui::kUiInvalidIndex };

        context.Bind( GetPipeline( pipeline ) );
        context.BindConstants( kParameterSlot, CompatibilityGameUiFilterParameters{
            .mRectangle = parameters.mRectangle,
            .mBounds = parameters.mBounds,
            .mScale = parameters.mScale,
            .mOffset = parameters.mOffset,
            .mTargetSize = parameters.mTargetSize,
            .mDirection = parameters.mDirection,
            .mFilter = hasFilter ? mFrame->mFilters[parameters.mFilter] : ui::UiFilter{},
            .mHasFilter = hasFilter ? 1u : 0u,
            .mMode = parameters.mMode,
            .mClipLevel = parameters.mClipLevel,
            .mSigma = parameters.mSigma,
        } );
        context.BindTexture( kPictureSlot, source );
        context.BindSampler( kSamplerSlot, mSampler );
        BindOptional( context, kClipMaskSlot, second );
        context.Draw( kGameUiFilterVertices );
    }
}// namespace mikoto::renderer
