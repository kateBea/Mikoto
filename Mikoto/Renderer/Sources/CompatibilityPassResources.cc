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

    auto BeginCompatibilityTarget( RasterContext &context, FGTextureHandle color, FGTextureHandle depth,
        rhi::Extent2D size, const rhi::Color &clear ) -> void {
        auto description{ RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( size.mWidth ), core::as<core::i32>( size.mHeight ) } )
            .AddRenderTarget( color, clear ) };

        if ( depth.mHandle ) {
            description.AddDepthTarget( depth );
        }

        context.BeginRender( description );
        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
            rhi::Viewport{ core::as<core::f32>( size.mWidth ), core::as<core::f32>( size.mHeight ) } ) );
    }
}// namespace mikoto::renderer
