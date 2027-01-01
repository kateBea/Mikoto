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

#include <Logging/Logger.hh>

#include <Renderer/ForwardRenderer/Passes/GuiModule.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>

#include <Scene/World.hh>
#include <Scene/Component.hh>

namespace mikoto::renderer {

    using namespace core;
    using namespace rhi;
    using namespace scene;

    GuiModule::GuiModule( renderer::rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto GuiModule::SetScene( const scene::World* scene, const bool showsOverlays ) -> void {
        mShowsOverlays = showsOverlays;
        mScene = scene;
    }

    auto GuiModule::SetCamera( const scene::Camera* camera ) -> void {
        mCamera = camera;
    }

    auto GuiModule::RegisterUploadPass( FrameGraph& graph ) -> void {
        mStream.CreateBuffers( graph, "Canvas" );

        // One ordered stream, built before either canvas pipeline draws from it.
        auto upload{ FGTask::Transfer( "Canvas_Upload", kPassGroup ) };
        mStream.DeclareUpload( upload );
        graph.AddTask( upload.Executes( [this]( TransferContext& ctx, core::Blackboard& ) {
            Upload( ctx );
        } ) );
    }

    auto GuiModule::RegisterRenderPass( FrameGraph& graph ) -> void {
        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Canvas_Sampler" )
            .SetFilter( renderer::rhi::SamplerFilter::eLinear )
            .SetWrap( renderer::rhi::SamplerWrapMode::eClampToEdge ) );

        RegisterWorldPass( graph );
        RegisterPixelArtPasses( graph );
        RegisterOverlayPass( graph );
    }

    auto GuiModule::RegisterWorldPass( FrameGraph& graph ) -> void {
        const auto pipeline{ graph.Create( CanvasStream::DescribePipeline( "Canvas_World", renderer::rhi::Format::eBGRA8_UNORM )
            .SetDepthTest( true )
            .SetDepthFormat( renderer::rhi::Format::eD32 ) ) };

        auto render{ FGTask::Raster( "Canvas_Render", kPassGroup ) };
        mStream.DeclareReads( render );
        graph.AddTask( render
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .RunsWhen( [this] { return mScene && WorldPainter::HasWorldQuads( *mScene ); } )
            .Executes( [this, pipeline]( RasterContext& ctx, core::Blackboard& b ) {
                DrawQuads( ctx, b, pipeline, 0, mWorldQuads );
            } ) );
    }

    auto GuiModule::RegisterOverlayPass( FrameGraph& graph ) -> void {
        const auto pipeline{ graph.Create( CanvasStream::DescribePipeline( "Canvas_Overlay", renderer::rhi::Format::eBGRA8_UNORM )
            .SetDepthFormat( renderer::rhi::Format::eD32 ) ) };

        auto render{ FGTask::Raster( "Canvas_RenderOverlay", kPassGroup ) };
        mStream.DeclareReads( render );
        graph.AddTask( render
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .RunsWhen( [this] { return mScene && mScene->HasAny<scene::CanvasComponent>(); } )
            .Executes( [this, pipeline]( RasterContext& ctx, core::Blackboard& b ) {
                DrawQuads( ctx, b, pipeline, mWorldQuads, mStream.GetCount() - mWorldQuads );
            } ) );
    }

    auto GuiModule::DrawQuads( RasterContext& ctx, core::Blackboard& blackboard, const FGPipelineHandle pipeline, const core::u32 first, const core::u32 count ) -> void {
        if ( count == 0 ) {
            return;
        }

        const auto [width, height]{ InferDimensions( mResolution ) };

        ctx.BeginRender( RenderBeginDescription{}
            .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
            .AddRenderTarget( blackboard.Get<PresentationPassData>().mColorImage, renderer::rhi::Color{}, renderer::rhi::LoadOp::eLoad )
            .AddDepthTarget( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget, renderer::rhi::LoadOp::eLoad ) );

        ctx.SetViewport( renderer::rhi::ViewportState{}
            .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<float>( width ), core::as<float>( height ) ) ) );

        mStream.Draw( ctx, CanvasDraw{
            .mPipeline = pipeline,
            .mSampler = mSampler,
            .mFirst = first,
            .mCount = count,
            .mTargetSize = { width, height },
        } );

        ctx.EndRender();
    }

    // Every block of the screen's pixels takes the color in its middle, from a copy of the image. Sprites already stand on
    // the blocks ( Camera::SnapToPixels ), so each of their pixels fills one.
    auto GuiModule::RegisterPixelArtPasses( FrameGraph& graph ) -> void {
        const auto dimensions{ renderer::rhi::GetRenderDimensions( mResolution ) };
        const auto image{ graph.GetData<PresentationPassData>().mColorImage };
        const auto isPixelArt{ [this] { return mCamera && mCamera->GetPixelSize() > 1; } };

        const auto copy{ graph.CreateTransient( FGTextureDescription{}
            .SetName( "PixelArt_Copy" )
            .SetWidth( dimensions.x )
            .SetHeight( dimensions.y )
            .SetFormat( renderer::rhi::Format::eBGRA8_UNORM )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource | renderer::rhi::TextureUsageFlagsBits::CopyDest ) ) };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "PixelArt_Blocks" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( renderer::rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "PixelArt_Frag.slang", FGStageType::ePixel ) ) };

        graph.AddTask( FGTask::Transfer( "PixelArt_Copy", kPassGroup )
            .CopySource( image )
            .CopyDestination( copy )
            .RunsWhen( isPixelArt )
            .Executes( [image, copy, dimensions]( TransferContext& ctx, core::Blackboard& ) {
                const renderer::rhi::TextureSlice slice{ .mWidth = dimensions.x, .mHeight = dimensions.y, .mDepth = 1 };
                ctx.CopyTexture( image, slice, copy, slice );
            } ) );

        graph.AddTask( FGTask::Raster( "PixelArt_Blocks", kPassGroup )
            .Reads( copy )
            .ColorAttachment( image )
            .RunsWhen( isPixelArt )
            .Executes( [this, pipeline, image, copy, dimensions]( RasterContext& ctx, core::Blackboard& ) {
                // Matches PixelArt_Frag DrawParams.
                struct Parameters {
                    core::float2 mSize{};
                    core::f32 mBlock{};
                    core::u32 mImage{};
                };

                const core::float2 size{ dimensions };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimensions.x ), core::as<core::i32>( dimensions.y ) } )
                    .AddRenderTarget( image, renderer::rhi::Color{}, renderer::rhi::LoadOp::eLoad ) );
                ctx.SetViewport( renderer::rhi::ViewportState{}.AddViewportAndScissorRect( renderer::rhi::Viewport( size.x, size.y ) ) );
                ctx.Bind( pipeline );
                ctx.SetParameters( Parameters{
                    .mSize = size,

                    // The image can have another size than the view it is shown in.
                    .mBlock = core::as<core::f32>( mCamera->GetPixelSize() ) * size.y / mCamera->GetViewPort().second,
                    .mImage = ctx.GetSRV( copy ),
                } );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );
    }

    auto GuiModule::Upload( TransferContext& ctx ) -> void {
        mStream.Begin();
        mWorldQuads = 0;

        if ( !mScene ) {
            return;
        }

        // Render targets can have a fixed resolution and be displayed in a
        // differently shaped viewport. Use the displayed camera dimensions
        // so the final image keeps the same UI scale on both axes.
        const auto [targetWidth, targetHeight]{ InferDimensions( mResolution ) };
        core::float2 viewportSize{ targetWidth, targetHeight };
        CanvasStreamSink sink{ ctx, mStream };

        if ( mCamera ) {
            const auto [width, height]{ mCamera->GetViewPort() };
            viewportSize = { width, height };
            mPainter.PaintWorld( sink, *mScene, *mCamera );
        }

        mWorldQuads = mStream.GetCount();

        if ( mShowsOverlays ) {
            mPainter.PaintScreen( sink, *mScene, viewportSize );
        }

        if ( mStream.IsTruncated() && !mReportedCapacity ) {
            MKT_CORE_LOGGER_WARN( "Canvas exceeded {} quads; excess elements were skipped.", kMaxQuads );
        }

        mReportedCapacity = mStream.IsTruncated();

        mStream.Upload( ctx );
    }
}// namespace mikoto::renderer
