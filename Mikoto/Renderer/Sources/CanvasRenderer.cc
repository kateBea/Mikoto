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
#include <future>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/CanvasRenderer.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>

#include <Text/TextLayout.hh>
#include <Text/Utility.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    static constexpr usize kMostQuads{ 32768 };
    static constexpr auto kFormat{ rhi::Format::eRGBA8_UNORM };

    // The image grows in steps, so that it isn't made again for each pixel while a window is resized.
    static constexpr u32 kSizeStep{ 256 };

    struct CanvasRenderer::View {
        uint2 mSize{};
        CanvasStream mStream{ kMostQuads };

        FGTextureHandle mImage{};
        FGPipelineHandle mPipeline{};
        FGSamplerHandle mSampler{};
        bool mIsDrawn{};

        eastl::unique_ptr<FrameGraph> mGraph{};
        std::future<void> mCompilation{};// Last, so that it ends before the graph goes.
    };

    CanvasRenderer::CanvasRenderer( const eastl::string_view name )
        : mName{ name } {
    }

    CanvasRenderer::~CanvasRenderer() = default;

    auto CanvasRenderer::Initialize() -> void {
        mGpuView = RenderSystem::Get()->GetContext()->GetGpuProfiler().AddView( mName );
    }

    auto CanvasRenderer::Shutdown() -> void {
        mNextView.reset();
        mView.reset();
    }

    auto CanvasRenderer::IsSupported() -> bool {
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        return device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BindlessDescriptorTables );
    }

    auto CanvasRenderer::Render( const Canvas &canvas, const CanvasPicture &picture ) -> void {
        MKT_BEGIN_PROFILER();

        if ( picture.mSize.x == 0 || picture.mSize.y == 0 || !IsSupported() ) {
            return;
        }

        const auto size{ ( picture.mSize + kSizeStep - 1u ) / kSizeStep * kSizeStep };

        if ( const auto &newest{ mNextView ? mNextView : mView }; !newest || newest->mSize != size ) {
            CreateView( size );
        }

        if ( mNextView && mNextView->mCompilation.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready ) {
            auto view{ eastl::move( mNextView ) };

            try {
                view->mCompilation.get();
                mView = eastl::move( view );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Cannot draw the canvas: {}", error.what() );
            }
        }

        if ( !mView ) {
            return;
        }

        mCanvas = &canvas;
        mPicture = picture;
        mView->mGraph->Execute();
        mView->mIsDrawn = true;
        mCanvas = nullptr;
    }

    auto CanvasRenderer::CreateView( const uint2 &size ) -> void {
        auto *system{ RenderSystem::GetPtr() };
        auto next{ eastl::make_unique<View>() };
        auto &view{ *next };
        view.mSize = size;
        view.mGraph = FrameGraph::Create( system->GetGpuDevice(), system->GetShaderLibrary() );
        auto &graph{ *view.mGraph };
        graph.SetGpuProfiler( system->GetContext()->GetGpuProfiler(), mGpuView );

        view.mStream.CreateBuffers( graph, mName );
        view.mImage = graph.Create( FGTextureDescription{}
            .SetName( string::Format( "{}_Image", mName ) )
            .SetWidth( size.x )
            .SetHeight( size.y )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetFormat( kFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        view.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( string::Format( "{}_Sampler", mName ) )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
        view.mPipeline = graph.Create( CanvasStream::DescribePipeline( string::Format( "{}_Pipeline", mName ), kFormat ) );

        auto upload{ FGTask::Transfer( string::Format( "{}_Upload", mName ) ) };
        view.mStream.DeclareUpload( upload );
        graph.AddTask( upload.Executes( [this, &view]( TransferContext &context, Blackboard & ) {
            Upload( context, view );
        } ) );

        auto render{ FGTask::Raster( string::Format( "{}_Render", mName ) ) };
        view.mStream.DeclareReads( render );
        graph.AddTask( render.ColorAttachment( view.mImage ).Executes( [this, &view]( RasterContext &context, Blackboard & ) {
            Draw( context, view );
        } ) );

        // Leaves the image ready for ImGui, which samples it outside the graph.
        graph.AddTask( FGTask::General( string::Format( "{}_Sampled", mName ) )
            .Reads( FGPipelineStage::ePixelShader, view.mImage )
            .Executes( []( GeneralContext &, Blackboard & ) {
            } ) );

        // Compiling can take a while the first time. The picture from before stays until then.
        view.mCompilation = std::async( std::launch::async, [&graph] { graph.Compile(); } );
        mNextView = eastl::move( next );
    }

    auto CanvasRenderer::Upload( TransferContext &context, View &view ) -> void {
        view.mStream.Begin();

        if ( mCanvas ) {
            // Canvas pixels to pixels of the picture, and those to clip space.
            const auto placement{ glm::scale( glm::translate( float4x4{ 1.0f }, float3{ mPicture.mOrigin, 0.0f } ), float3{ mPicture.mScale, mPicture.mScale, 1.0f } ) };
            const auto projection{ text::ScreenTextProjection( static_cast<f32>( view.mSize.x ), static_cast<f32>( view.mSize.y ) ) * placement };
            view.mStream.AddRectangle( projection, { {}, mPicture.mRootSize }, mPicture.mBackdrop );
            CanvasStreamSink sink{ context, view.mStream };
            mPainter.Paint( sink, *mCanvas, projection, mPicture.mRootSize );
        }

        view.mStream.Upload( context );
    }

    auto CanvasRenderer::Draw( RasterContext &context, const View &view ) const -> void {
        const auto &surroundings{ mPicture.mSurroundings };
        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ static_cast<i32>( view.mSize.x ), static_cast<i32>( view.mSize.y ) } )
            .AddRenderTarget( view.mImage, rhi::Color{ surroundings.r, surroundings.g, surroundings.b, surroundings.a } ) );
        context.SetViewport( rhi::ViewportState{}
            .AddViewportAndScissorRect( rhi::Viewport( static_cast<f32>( view.mSize.x ), static_cast<f32>( view.mSize.y ) ) ) );

        view.mStream.Draw( context, {
            .mPipeline = view.mPipeline,
            .mSampler = view.mSampler,
            .mCount = view.mStream.GetCount(),
            .mTargetSize = float2{ view.mSize },
        } );
        context.EndRender();
    }

    auto CanvasRenderer::GetImage() const -> rhi::TextureHandle {
        return mView && mView->mIsDrawn ? mView->mGraph->GetTexture( mView->mImage ) : rhi::TextureHandle{};
    }

    auto CanvasRenderer::GetImageSize() const -> uint2 {
        return mView ? mView->mSize : uint2{};
    }
}// namespace mikoto::renderer
