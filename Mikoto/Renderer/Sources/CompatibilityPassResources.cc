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
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>

namespace mikoto::renderer {
    auto CreateCompatibilityFullscreenPipeline( FrameGraph &graph, eastl::string_view name,
        eastl::string_view fragmentShader, rhi::Format output, bool extraSource ) -> FGPipelineHandle {
        auto description{ FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( output )
            .PushShader( "../compatibility/slang/CompatibilityFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( fragmentShader, FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kFullscreenParameterSlot ) )
            .AddBinding( rhi::BindingLayoutItem::TextureSRV( kFullscreenSourceSlot ) )
            .AddBinding( rhi::BindingLayoutItem::Sampler( kFullscreenSamplerSlot ) ) };

        if ( extraSource ) {
            description.AddBinding( rhi::BindingLayoutItem::TextureSRV( kFullscreenExtraSourceSlot ) );
        }

        return graph.Create( description );
    }

    static auto OpenTarget( RasterContext &context, const FGTextureHandle color, const FGTextureHandle depth, const rhi::Extent2D size,
        const rhi::Color &clear, const rhi::LoadOp load ) -> void {
        auto description{ RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( size.mWidth ), core::as<core::i32>( size.mHeight ) } )
            .AddRenderTarget( color, clear, load ) };

        if ( depth.mHandle ) {
            description.AddDepthTarget( depth, load );
        }

        context.BeginRender( description );
        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
            rhi::Viewport{ core::as<core::f32>( size.mWidth ), core::as<core::f32>( size.mHeight ) } ) );
    }

    auto BeginCompatibilityTarget( RasterContext &context, FGTextureHandle color, FGTextureHandle depth,
        rhi::Extent2D size, const rhi::Color &clear ) -> void {
        OpenTarget( context, color, depth, size, clear, rhi::LoadOp::eClear );
    }

    auto ContinueCompatibilityTarget( RasterContext &context, FGTextureHandle color, FGTextureHandle depth, rhi::Extent2D size ) -> void {
        OpenTarget( context, color, depth, size, {}, rhi::LoadOp::eLoad );
    }

    auto MakeCompatibilityCanvasDraw( const CompatibilityTargets &targets, const FixedCanvasPart &part,
        const FixedCanvasPipelines &pipelines ) -> FixedCanvasDraw {
        return FixedCanvasDraw{
            .mPart = part,
            .mPipelines = pipelines,
            .mTargetSize = { targets.mSize.mWidth, targets.mSize.mHeight },
            .mSampler = targets.mClampSampler,
            .mFallback = targets.mFallback,
        };
    }

    auto SetPassEnabled( FrameGraph &graph, const eastl::string_view pass, const bool isEnabled ) -> void {
        isEnabled ? graph.EnablePass( pass ) : graph.DisablePass( pass );
    }
}// namespace mikoto::renderer
