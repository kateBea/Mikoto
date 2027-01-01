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

#include <Core/Profiler.hh>

#include <Renderer/CompatibilityRenderer/Passes/CompatibilityGameUiBinder.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/GameUiBinder.hh>
#include <Renderer/ForwardRenderer/Passes/GameUiTableBinder.hh>

namespace mikoto::renderer {

    using namespace core;

    auto GameUiFrame::Clear() -> void {
        mLists.clear();
        mRecords.clear();
        mGradients.clear();
        mFilters.clear();
        mTextures.clear();
    }

    auto GameUiBinder::Create( const FrameGraph &graph ) -> eastl::unique_ptr<GameUiBinder> {
        if ( graph.IsBindless() ) {
            return eastl::make_unique<GameUiTableBinder>();
        }

        return eastl::make_unique<CompatibilityGameUiBinder>();
    }

    auto GameUiBinder::CreateGeometryBuffers( FrameGraph &graph, const rhi::BufferUsageFlags vertices, const rhi::BufferUsageFlags indices ) -> void {
        const auto create{ [&graph]( const eastl::string_view name, const usize bytes, const rhi::BufferUsageFlags usage ) {
            FGBufferDescription description{};
            description.SetName( name )
                .SetSizeBytes( bytes )
                .SetHeapType( rhi::HeapType::eDeviceLocal )
                .SetUsage( usage | rhi::BufferUsageFlagsBits::CopyDest );

            if ( usage & rhi::BufferUsageFlagsBits::Index ) {
                description.SetFormat( rhi::Format::eR32_UINT );
            }

            return graph.Create( description );
        } };

        mVertices = create( "GameUi_Vertices", kMaxVertices * sizeof( ui::UiVertex ), vertices );
        mIndices = create( "GameUi_Indices", kMaxIndices * sizeof( u32 ), indices );
    }

    auto GameUiBinder::UploadGeometry( TransferContext &context, const GameUiFrame &frame ) const -> void {
        usize vertices{};
        usize indices{};

        for ( const auto *list: frame.mLists ) {
            context.UploadArray( mVertices, vertices * sizeof( ui::UiVertex ), list->mVertices );
            context.UploadArray( mIndices, indices * sizeof( u32 ), list->mIndices );
            vertices += list->mVertices.size();
            indices += list->mIndices.size();
        }
    }

    auto GameUiBinder::CreatePipelines( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        // Colours arrive premultiplied: the source adds as it is, covering by its alpha.
        const rhi::BlendState over{
            .mSrcColorFactor = rhi::BlendFactor::eOne,
            .mDstColorFactor = rhi::BlendFactor::eOneMinusSrcAlpha,
            .mSrcAlphaFactor = rhi::BlendFactor::eOne,
            .mDstAlphaFactor = rhi::BlendFactor::eOneMinusSrcAlpha,
        };

        // Clip shapes count up.
        const rhi::BlendState add{
            .mSrcColorFactor = rhi::BlendFactor::eOne,
            .mDstColorFactor = rhi::BlendFactor::eOne,
            .mSrcAlphaFactor = rhi::BlendFactor::eOne,
            .mDstAlphaFactor = rhi::BlendFactor::eOne,
        };

        const auto describe{ [this]( const eastl::string_view name, const ShaderKind kind, const rhi::Format format ) {
            auto description{ FGPipelineDescription{}
                .SetName( name )
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetCullMode( rhi::CullMode::eNone )
                .SetTopology( rhi::PrimitiveTopology::eTriangleList )
                .SetDepthTest( false )
                .SetDepthWrite( false )
                .SetBlendEnable( false )
                .AddColorFormat( format ) };
            Describe( description, kind );
            return description;
        } };

        const auto blended{ []( FGPipelineDescription description, const rhi::BlendState &blend ) {
            description.SetBlendEnable( true ).SetAlphaBlendState( blend );
            return description;
        } };

        const auto create{ [this, &graph]( const GameUiPipeline pipeline, const FGPipelineDescription &description ) {
            mPipelines[static_cast<usize>( pipeline )] = graph.Create( description );
        } };

        constexpr auto kClipFormat{ rhi::Format::eR8_UNORM };

        // Panels sit in the scene, behind what is in front of them; screen documents cover everything.
        auto panels{ blended( describe( "GameUi_Panels", ShaderKind::eDraw, kGameUiImageFormat ), over ) };
        panels.SetDepthTest( true ).SetDepthFormat( rhi::Format::eD32 );
        create( GameUiPipeline::ePanels, panels );
        create( GameUiPipeline::eLayers, blended( describe( "GameUi_Layers", ShaderKind::eDraw, kGameUiImageFormat ), over ) );

        create( GameUiPipeline::eClipAdd, blended( describe( "GameUi_ClipAdd", ShaderKind::eClipShape, kClipFormat ), add ) );
        create( GameUiPipeline::eClipErase, describe( "GameUi_ClipErase", ShaderKind::eClipShape, kClipFormat ) );

        create( GameUiPipeline::eFilter, describe( "GameUi_Filter", ShaderKind::eFilter, kGameUiImageFormat ) );
        create( GameUiPipeline::eComposite, blended( describe( "GameUi_Composite", ShaderKind::eFilter, kGameUiImageFormat ), over ) );

        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "GameUi_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
    }

    auto GameUiBinder::GetPipeline( const GameUiPipeline pipeline ) const -> FGPipelineHandle {
        return mPipelines[static_cast<usize>( pipeline )];
    }
}// namespace mikoto::renderer
