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
#include <exception>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/InterfacePicture.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer {

    using namespace core;

    static constexpr rhi::Format kFormat{ rhi::Format::eBGRA8_UNORM };
    static constexpr u32 kShrink{ 2 };

    static auto GetSmallSize( const uint2 size ) -> uint2 {
        return glm::max( size / kShrink, uint2{ 1 } );
    }

    static auto SetViewport( RasterContext &context, const uint2 size ) -> void {
        context.SetViewport( rhi::ViewportState{}
            .AddViewportAndScissorRect( rhi::Viewport( as<f32>( size.x ), as<f32>( size.y ) ) ) );
    }

    InterfacePicture::Graph::Graph( const uint2 size )
        : mInterface{ size }, mSize{ size } {
    }

    auto InterfacePicture::IsAvailable() -> bool {
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        return device->IsGraphicsApi( rhi::GraphicsAPI::eVulkan ) || device->IsGraphicsApi( rhi::GraphicsAPI::eD3D12 );
    }

    auto InterfacePicture::GetPicture( const f32 scale ) const -> rhi::TextureHandle {
        if ( !mGraph || !mGraph->mHasRun ) {
            return {};
        }

        return mGraph->mGraph->GetTexture( scale * as<f32>( kShrink ) < 1.0f ? mGraph->mSmallPicture : mGraph->mPicture );
    }

    auto InterfacePicture::RegisterClear( Graph &graph ) -> void {
        graph.mGraph->AddTask( FGTask::Raster( "InterfacePicture.Clear", GameUiModule::kPassGroup )
            .ColorAttachment( graph.mPicture )
            .Executes( [&graph]( RasterContext &context, core::Blackboard & ) {
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( graph.mSize.x ), as<i32>( graph.mSize.y ) } )
                    .AddRenderTarget( graph.mPicture, rhi::Color{ graph.mColor } ) );
                context.EndRender();
            } ) );
    }

    // Halves it: a pixel's middle falls between four of the large one, so one filtered read is their average.
    auto InterfacePicture::RegisterShrink( Graph &graph ) -> void {
        graph.mShrinkPipeline = graph.mGraph->Create( FGPipelineDescription{}
            .SetName( "InterfacePicture_Shrink" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetCullMode( rhi::CullMode::eNone )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( kFormat )
            .PushShader( "GameUiFilter_Vert.slang", FGStageType::eVertex )
            .PushShader( "GameUiFilter_Frag.slang", FGStageType::ePixel ) );

        graph.mSampler = graph.mGraph->Create( FGSamplerDescription{}
            .SetName( "InterfacePicture_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        graph.mGraph->AddTask( FGTask::Raster( "InterfacePicture.Shrink", GameUiModule::kPassGroup )
            .Reads( graph.mPicture )
            .ColorAttachment( graph.mSmallPicture )
            .Executes( [&graph]( RasterContext &context, core::Blackboard & ) {
                const auto size{ GetSmallSize( graph.mSize ) };

                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( size.x ), as<i32>( size.y ) } )
                    .AddRenderTarget( graph.mSmallPicture, rhi::kColorBlack ) );
                SetViewport( context, size );
                context.Bind( graph.mShrinkPipeline );
                context.SetParameters( GameUiFilterParameters{
                    .mRectangle = float4{ 0.0f, 0.0f, float2{ size } },
                    .mBounds = float4{ 0.0f, 0.0f, float2{ graph.mSize } },
                    .mScale = float2{ graph.mSize } / float2{ size },
                    .mTargetSize = float2{ size },
                    .mSource = context.GetSRV( graph.mPicture ),
                    .mSampler = context.GetSampler( graph.mSampler ),
                } );
                context.Draw( kGameUiFilterVertices );
                context.EndRender();
            } ) );

        // Whoever shows them is outside this graph: they stay readable by shaders.
        graph.mGraph->AddTask( FGTask::General( "InterfacePicture.Shown", GameUiModule::kPassGroup )
            .Reads( FGPipelineStage::ePixelShader, graph.mPicture )
            .Reads( FGPipelineStage::ePixelShader, graph.mSmallPicture )
            .Executes( []( GeneralContext &, core::Blackboard & ) {
            } ) );
    }

    auto InterfacePicture::Build( const uint2 size ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto *system{ RenderSystem::GetPtr() };
        auto &profiler{ system->GetContext()->GetGpuProfiler() };

        if ( mGpuView == GpuView::kNone ) {
            mGpuView = profiler.AddView( "Interface preview" );
        }

        auto build{ eastl::make_unique<Graph>( size ) };
        build->mGraph = FrameGraph::Create( system->GetGpuDevice(), system->GetShaderLibrary() );
        build->mGraph->SetPassCullingEnabled( false );
        build->mGraph->SetGpuProfiler( profiler, mGpuView );

        const auto create{ [&build]( const eastl::string_view name, const uint2 extent, const rhi::Format format, const rhi::TextureUsageFlags usage ) {
            return build->mGraph->Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( extent.x )
                .SetHeight( extent.y )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetFormat( format )
                .SetUsage( usage ) );
        } };

        const auto color{ rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource };
        build->mPicture = create( "InterfacePicture", size, kFormat, color );
        build->mSmallPicture = create( "InterfacePicture_Small", GetSmallSize( size ), kFormat, color );

        // Nothing is in front of an interface here, but its pass wants a depth.
        const auto depth{ create( "InterfacePicture_Depth", size, rhi::Format::eD32, rhi::TextureUsageFlagsBits::DepthTarget ) };

        RegisterClear( *build );
        build->mInterface.RegisterUploadPass( *build->mGraph );
        build->mInterface.RegisterRenderPass( *build->mGraph, build->mPicture, depth, true );
        RegisterShrink( *build );

        build->mCompilation = std::async( std::launch::async, [graph = build->mGraph.get()] { graph->Compile(); } );
        mBuild = eastl::move( build );
    }

    // Two triangles over all of it, with as much of the picture as has its shape.
    auto InterfacePicture::FillBackground( const InterfacePictureInputs &inputs ) -> void {
        mBackground.Clear();
        mBackground.mSize = inputs.mSize;

        const auto &texture{ inputs.mBackground };
        const float2 size{ inputs.mSize };
        const float2 source{ as<f32>( texture->GetWidth() ), as<f32>( texture->GetHeight() ) };
        const auto scale{ glm::max( size.x / source.x, size.y / source.y ) };
        const auto shown{ size / ( source * scale ) };
        const auto start{ ( float2{ 1.0f } - shown ) * 0.5f };

        static constexpr u32 kWhite{ 0xFFFFFFFFu };
        static constexpr float2 kCorners[]{ { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } };

        for ( const auto &corner: kCorners ) {
            mBackground.mVertices.push_back( { .mPositionUv = float4{ corner * size, start + corner * shown }, .mColor = kWhite } );
        }

        mBackground.mIndices = { 0, 1, 2, 0, 2, 3 };
        mBackground.mTextures.push_back( { .mTexture = texture, .mFlags = rhi::GetFormatInfo( texture->GetFormat() ).mIsSRGB ? ui::kUiTextureSrgb : 0u } );
        mBackground.mCommands.push_back( {
            .mIndexCount = as<u32>( mBackground.mIndices.size() ),
            .mTexture = 0,
            .mScissor = uint4{ 0, 0, inputs.mSize },
        } );
    }

    auto InterfacePicture::Render( const InterfacePictureInputs &inputs ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mBuild && mBuild->mCompilation.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready ) {
            auto build{ eastl::move( mBuild ) };

            try {
                build->mCompilation.get();
                mGraph = eastl::move( build );
            } catch ( const std::exception &error ) {
                mError = error.what();
            }
        }

        const bool fits{ mGraph && mGraph->mSize == inputs.mSize };

        if ( !fits && !mBuild && mError.empty() ) {
            Build( inputs.mSize );
        }

        if ( !fits ) {
            return;
        }

        if ( inputs.mBackground ) {
            FillBackground( inputs );
        }
        else {
            mBackground.Clear();
        }

        mGraph->mColor = float4{ inputs.mColor, 1.0f };
        mGraph->mInterface.SetTarget( inputs.mTarget, inputs.mBackground ? &mBackground : nullptr );
        mGraph->mGraph->Execute();
        mGraph->mHasRun = true;
    }

    auto InterfacePicture::Clear() -> void {
        mBuild.reset();
        mGraph.reset();
        mBackground = {};
        mError.clear();
    }

    auto InterfacePicture::GetError() const -> const eastl::string & {
        return mError;
    }
}// namespace mikoto::renderer
