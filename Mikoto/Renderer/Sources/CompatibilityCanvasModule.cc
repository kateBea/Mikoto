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

#include <Scene/Camera.hh>
#include <Scene/World.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphTask.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityCanvasModule.hh>

namespace mikoto::renderer {
    // Matches CompatibilityPixelArt_Frag.slang.
    struct alignas( 16 ) CompatibilityPixelArtParameters {
        core::float2 mSize{};
        core::f32 mBlock{};
    };

    auto CompatibilityCanvasModule::Register( FrameGraph &graph, const CompatibilityTargets &targets, const FGTextureHandle display ) -> void {
        MKT_BEGIN_PROFILER();

        mStream.Register( graph, "Compatibility.Canvas", kPassGroup );
        mWorldPipelines = FixedCanvasStream::CreatePipelines( graph,
            FixedCanvasStream::DescribePipeline( "Compatibility.WorldCanvas", kCompatibilityOutputFormat )
                .SetDepthTest( true )
                .SetDepthFormat( kCompatibilityDepthFormat ) );
        mScreenPipelines = FixedCanvasStream::CreatePipelines( graph,
            FixedCanvasStream::DescribePipeline( "Compatibility.ScreenCanvas", kCompatibilityOutputFormat ) );

        auto world{ FGTask::Raster( kWorldPass, kPassGroup ) };
        mStream.DeclareReads( world );
        graph.AddTask( world
            .Reads( targets.mFallback )
            .ColorAttachment( display )
            .DepthAttachment( targets.mSceneDepth, FGResourceAccess::eRead )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                ContinueCompatibilityTarget( context, display, targets.mSceneDepth, targets.mSize );
                mStream.Draw( context, MakeCompatibilityCanvasDraw( targets, mWorld, mWorldPipelines ) );
                context.EndRender();
            } ) );

        RegisterPixelArt( graph, targets, display );

        auto screen{ FGTask::Raster( kScreenPass, kPassGroup ) };
        mStream.DeclareReads( screen );
        graph.AddTask( screen
            .Reads( targets.mFallback )
            .ColorAttachment( display )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                ContinueCompatibilityTarget( context, display, {}, targets.mSize );
                mStream.Draw( context, MakeCompatibilityCanvasDraw( targets, mScreen, mScreenPipelines ) );
                context.EndRender();
            } ) );
    }

    // Every block of the screen's pixels takes the color in its middle, from a copy of the image ( GuiModule::RegisterPixelArtPasses ).
    auto CompatibilityCanvasModule::RegisterPixelArt( FrameGraph &graph, const CompatibilityTargets &targets, const FGTextureHandle display ) -> void {
        mPixelCopy = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.PixelArtCopy" )
            .SetWidth( targets.mSize.mWidth )
            .SetHeight( targets.mSize.mHeight )
            .SetFormat( kCompatibilityOutputFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );
        mPixelPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.PixelArtPipeline",
            "../compatibility/slang/CompatibilityPixelArt_Frag.slang", kCompatibilityOutputFormat );

        graph.AddTask( FGTask::Transfer( kPixelCopyPass, kPassGroup )
            .CopySource( display )
            .CopyDestination( mPixelCopy )
            .Executes( [this, &targets, display]( TransferContext &context ) {
                const rhi::TextureSlice slice{ .mWidth = targets.mSize.mWidth, .mHeight = targets.mSize.mHeight, .mDepth = 1 };
                context.CopyTexture( display, slice, mPixelCopy, slice );
            } ) );

        graph.AddTask( FGTask::Raster( kPixelPass, kPassGroup )
            .Samples( mPixelCopy )
            .ColorAttachment( display )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                ContinueCompatibilityTarget( context, display, {}, targets.mSize );
                context.Bind( mPixelPipeline );
                context.BindConstants( kFullscreenParameterSlot, CompatibilityPixelArtParameters{
                    .mSize = { targets.mSize.mWidth, targets.mSize.mHeight },
                    .mBlock = mPixelBlock,
                } );
                context.BindTexture( kFullscreenSourceSlot, mPixelCopy );
                context.BindSampler( kFullscreenSamplerSlot, targets.mClampSampler );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );
    }

    auto CompatibilityCanvasModule::Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera,
        const CompatibilityTargets &targets ) -> void {
        MKT_BEGIN_PROFILER();

        mStream.Begin();
        bool hasLargePixels{};

        if ( world && camera ) {
            // The image can have another size than the view it is shown in.
            const auto [width, height]{ camera->GetViewPort() };
            hasLargePixels = camera->GetPixelSize() > 1;
            mPixelBlock = core::as<core::f32>( camera->GetPixelSize() ) * core::as<core::f32>( targets.mSize.mHeight ) / height;

            mPainter.PaintWorld( mStream, *world, *camera );
            mWorld = mStream.TakePart();
            mPainter.PaintScreen( mStream, *world, { width, height } );
        }
        else {
            mWorld = {};
        }

        mScreen = mStream.TakePart();
        mStream.Prepare( graph );
        SetPassEnabled( graph, kWorldPass, mWorld.mBatchCount != 0 );
        SetPassEnabled( graph, kScreenPass, mScreen.mBatchCount != 0 );
        SetPassEnabled( graph, kPixelCopyPass, hasLargePixels );
        SetPassEnabled( graph, kPixelPass, hasLargePixels );
    }
}// namespace mikoto::renderer
