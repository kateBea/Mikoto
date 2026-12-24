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

#include <imgui.h>

#include <Core/Profiler.hh>

#include <ImGui/ImGuiService.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Assets/AssetRegistryService.hh>

#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/PhysicsDebugRenderer.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::asset;
    using namespace mikoto::filesystem;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    // Relative to the world's origin: subtracted in double precision, then narrowed.
    MKT_NODISCARD static auto ToRelative( const core::double3 &position, const core::double3 &origin ) -> core::float4 {
        return core::float4{ core::float3{ position - origin }, 0.0f };
    }

    MKT_NODISCARD static auto ToDebugVertex( const core::double3 &position, const core::float4 &color, const core::double3 &origin ) -> DebugVertex {
        return { .mPosition = core::float4{ core::float3{ position - origin }, 1.0f }, .mColor = color };
    }

    auto PhysicsDebugRendererSimpleCreateInfo::SetName( eastl::string_view name ) -> PhysicsDebugRendererSimpleCreateInfo& {
        MKT_BEGIN_PROFILER();
        mName = name;
        return *this;
    }

    auto PhysicsDebugRendererSimpleCreateInfo::SetDevice( renderer::rhi::IGpuDevice* device ) -> PhysicsDebugRendererSimpleCreateInfo& {
        MKT_BEGIN_PROFILER();
        mDevice = device;
        return *this;
    }

    auto PhysicsDebugRendererSimpleCreateInfo::SetShaderBasePath( eastl::string_view path ) -> PhysicsDebugRendererSimpleCreateInfo& {
        MKT_BEGIN_PROFILER();
        mShaderBasePath = path;
        return *this;
    }

    auto PhysicsDebugRendererSimpleCreateInfo::SetRenderResolution( renderer::rhi::RenderResolution resolution ) -> PhysicsDebugRendererSimpleCreateInfo& {
        MKT_BEGIN_PROFILER();
        mResolution = resolution;
        return *this;
    }

    PhysicsDebugRendererSimple::PhysicsDebugRendererSimple( const PhysicsDebugRendererSimpleCreateInfo& desc )
        : mDevice{ desc.mDevice } {
        MKT_BEGIN_PROFILER();
        const auto [width, height]{ InferDimensions( desc.mResolution ) };
        mRenderWidth = core::as<core::u32>( width );
        mRenderHeight = core::as<core::u32>( height );
    }

    auto PhysicsDebugRendererSimple::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        if ( !mDevice || !mDevice->IsGraphicsApi( renderer::rhi::GraphicsAPI::eVulkan ) ) {
            MKT_CORE_LOGGER_WARN( "PhysicsDebugRendererSimple expects Vulkan" );
            return;
        }

        InitSimpleDrawPasses();
        mIsSupported = true;
    }

    auto PhysicsDebugRendererSimple::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsSupported ) {
            return;
        }

        mDevice->WaitIdle();
        mGraph.reset();
        mColorImageTriangles.Reset();
        mColorImageLines.Reset();
        mIsSupported = false;
    }

    auto PhysicsDebugRendererSimple::Render() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsSupported || !mCamera ) {
            return;
        }

        mGraph->Execute();
        RenderTexts();
    }

    auto PhysicsDebugRendererSimple::SetCamera( const scene::Camera* camera ) -> void {
        MKT_BEGIN_PROFILER();
        mCamera = camera;
    }

    auto PhysicsDebugRendererSimple::SetOrigin( const core::double3 &origin ) -> void {
        mOrigin = origin;
    }

    auto PhysicsDebugRendererSimple::BeginFrame() -> void {
        MKT_BEGIN_PROFILER();
        mLines.clear();
        mTriangles.clear();
        mTexts.clear();
        mDroppedLines = 0;
    }

    auto PhysicsDebugRendererSimple::DrawLine( const core::double3 &from, const core::double3 &to, const core::float4 &color ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mLines.size() >= kMaxLines ) {
            ++mDroppedLines;
            return;
        }

        mLines.push_back( { .mFrom = ToDebugVertex( from, color, mOrigin ), .mTo = ToDebugVertex( to, color, mOrigin ) } );
    }

    auto PhysicsDebugRendererSimple::DrawTriangle( const core::double3 &a, const core::double3 &b, const core::double3 &c, const core::float4 &color ) -> void {
        MKT_BEGIN_PROFILER();

        // Constraint limits and arrow heads can emit triangles even in wireframe mode.
        DrawLine( a, b, color );
        DrawLine( b, c, color );
        DrawLine( c, a, color );

        if ( mTriangles.size() == kMaxVerticesTriangles ) {
            return;
        }

        mTriangles.push_back( { .mV1 = ToDebugVertex( a, color, mOrigin ), .mV2 = ToDebugVertex( b, color, mOrigin ), .mV3 = ToDebugVertex( c, color, mOrigin ) } );
    }

    auto PhysicsDebugRendererSimple::DrawText3D( const core::double3 &position, eastl::string_view text, const core::float4 &color, const core::f32 height ) -> void {
        MKT_BEGIN_PROFILER();
        mTexts.push_back( { .mPosition = ToRelative( position, mOrigin ), .mColor = color, .mHeight = height, .mText = { text.data(), text.size() } } );
    }


    auto PhysicsDebugRendererSimple::InitSimpleDrawPasses() -> void {
        MKT_BEGIN_PROFILER();
        mGraph = FrameGraph::Create( mDevice, RenderSystem::Get().GetShaderLibrary() );
        mLinesBuffer = mGraph->Create( FGBufferDescription{}
            .SetName( "PhysicsDebug.Lines" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( sizeof( DebugLine ) * kMaxVerticesLines ) );
        mTrianglesBuffer = mGraph->Create( FGBufferDescription{}
            .SetName( "PhysicsDebug.Triangles" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( sizeof( DebugTriangle ) * kMaxVerticesTriangles ) );

        const auto color{ [&]( const char* name ) {
            return mGraph->Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( mRenderWidth )
                .SetHeight( mRenderHeight )
                .SetFormat( rhi::Format::eBGRA8_UNORM )
                .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        } };
        const auto depth{ [&]( const char* name ) {
            return mGraph->Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( mRenderWidth )
                .SetHeight( mRenderHeight )
                .SetFormat( rhi::Format::eD32 )
                .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget ) );
        } };
        mLinesColorTarget = color( "PhysicsDebug.LinesColor" );
        mTrianglesColorTarget = color( "PhysicsDebug.TrianglesColor" );
        mLinesDepthTarget = depth( "PhysicsDebug.LinesDepth" );
        mTrianglesDepthTarget = depth( "PhysicsDebug.TrianglesDepth" );

        auto pipeline{ FGPipelineDescription{}
            .SetName( "PhysicsDebug.LinesPipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eLineList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetBlendEnable( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "PhysicsDebugSimple_Vert.slang", FGStageType::eVertex )
            .PushShader( "PhysicsDebugSimple_Frag.slang", FGStageType::ePixel ) };
        mPipelineLines = mGraph->Create( pipeline );
        mPipelineTriangles = mGraph->Create( pipeline
            .SetName( "PhysicsDebug.TrianglesPipeline" )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList ) );

        mGraph->AddTask( FGTask::Transfer( "PhysicsDebug.Upload" )
            .CopyDestination( mLinesBuffer )
            .CopyDestination( mTrianglesBuffer )
            .Executes( [this]( TransferContext& context, core::Blackboard& ) {
                MKT_ASSERT( mLines.size() <= kMaxVerticesLines && mTriangles.size() <= kMaxVerticesTriangles, "Exceeded debug buffer capacity" );

                if ( !mLines.empty() ) {
                    context.Upload( mLinesBuffer, 0, mLines.data(), MKT_VECTOR_SIZE_BYTES( mLines ) );
                }

                if ( !mTriangles.empty() ) {
                    context.Upload( mTrianglesBuffer, 0, mTriangles.data(), MKT_VECTOR_SIZE_BYTES( mTriangles ) );
                }
            } ) );

        mGraph->AddTask( FGTask::Raster( "PhysicsDebug.RenderLines" )
            .Reads( FGPipelineStage::eVertexShader, mLinesBuffer )
            .ColorAttachment( mLinesColorTarget )
            .DepthAttachment( mLinesDepthTarget )
            .Executes( [this]( RasterContext& context, core::Blackboard& ) {
                RenderLines( context );
            } ) );
        mGraph->AddTask( FGTask::Raster( "PhysicsDebug.RenderTriangles" )
            .Reads( FGPipelineStage::eVertexShader, mTrianglesBuffer )
            .ColorAttachment( mTrianglesColorTarget )
            .DepthAttachment( mTrianglesDepthTarget )
            .Executes( [this]( RasterContext& context, core::Blackboard& ) {
                RenderTriangles( context );
            } ) );

        // The editor samples both previews after this graph has finished.
        mGraph->AddTask( FGTask::Raster( "PhysicsDebug.SampledOutput" )
            .Reads( mLinesColorTarget )
            .Reads( mTrianglesColorTarget )
            .Executes( []( RasterContext&, core::Blackboard& ) {
            } ) );
        mGraph->Compile();
        mColorImageLines = mGraph->GetTexture( mLinesColorTarget );
        mColorImageTriangles = mGraph->GetTexture( mTrianglesColorTarget );
    }

    auto PhysicsDebugRendererSimple::RenderLines( RasterContext& context ) -> void {
        MKT_BEGIN_PROFILER();
        struct CameraData {
            core::float4x4 mViewProjection{};
            core::u64 mVertices{};
        } params{
            .mViewProjection = mCamera->GetProjection() * mCamera->GetViewMatrix(),
            .mVertices = context.GetAddress( mLinesBuffer )
        };
        context.SetParameters( params );
        // Clear empty previews too, so stale shapes disappear when drawing stops.
        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( mRenderWidth ), core::as<core::i32>( mRenderHeight ) } )
            .AddDepthTarget( mLinesDepthTarget )
            .AddRenderTarget( mLinesColorTarget, rhi::kColorBlack ) );
        context.SetViewport( rhi::ViewportState{}
            .AddViewportAndScissorRect( Viewport( mRenderWidth, mRenderHeight ) ) );
        context.Bind( mPipelineLines );

        if ( !mLines.empty() ) {
            context.Draw( core::as<core::u32>( mLines.size() ) * 2 );
        }

        context.EndRender();
        mLines.clear();
    }

    auto PhysicsDebugRendererSimple::RenderTexts() -> void {
        MKT_BEGIN_PROFILER();
        mTexts.clear();
    }

    auto PhysicsDebugRendererSimple::RenderTriangles( RasterContext& context ) -> void {
        MKT_BEGIN_PROFILER();
        struct CameraData {
            core::float4x4 mViewProjection{};
            core::u64 mVertices{};
        } params{
            .mViewProjection = mCamera->GetProjection() * mCamera->GetViewMatrix(),
            .mVertices = context.GetAddress( mTrianglesBuffer )
        };
        context.SetParameters( params );
        // Clear empty previews too, so stale shapes disappear when drawing stops.
        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( mRenderWidth ), core::as<core::i32>( mRenderHeight ) } )
            .AddDepthTarget( mTrianglesDepthTarget )
            .AddRenderTarget( mTrianglesColorTarget, rhi::kColorBlack ) );
        context.SetViewport( rhi::ViewportState{}
            .AddViewportAndScissorRect( Viewport( mRenderWidth, mRenderHeight ) ) );
        context.Bind( mPipelineTriangles );

        if ( !mTriangles.empty() ) {
            context.Draw( core::as<core::u32>( mTriangles.size() ) * 3 );
        }

        context.EndRender();
        mTriangles.clear();
    }

    auto PhysicsDebugRendererSimple::DisplayImGuiWindowTriangles( bool& open ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsSupported ) {
            return;
        }

        ImGui::SetNextWindowSize( ImVec2( 420.0f, 500.0f ), ImGuiCond_FirstUseEver );

        if ( ImGui::Begin( "Physics Debug Triangles", &open ) ) {
            auto imageID{ imgui::ImGuiService::Get()->GetTextureID( mColorImageTriangles ) };
            ImGui::Image( imageID, ImVec2{ 1280, 720 } );

            ImGui::Spacing();
            ImGui::Separator();

            ImGui::Text( "FPS: %.1f", ImGui::GetIO().Framerate );
            ImGui::Text( "Frame Time: %.3f ms", 1000.0f / ImGui::GetIO().Framerate );

            ImGui::Spacing();
            ImGui::Separator();

            static core::f32 rotationSpeed{ 1.0f };
            static eastl::array<core::f32, 4> clearColor{ 0.10f, 0.10f, 0.12f, 1.0f };

            ImGui::SliderFloat( "Rotation Speed", &rotationSpeed, 0.0f, 10.0f );
            ImGui::ColorEdit4( "Clear Color", clearColor.data() );

            ImGui::Spacing();
            ImGui::Separator();
        }

        ImGui::End();
    }

    auto PhysicsDebugRendererSimple::DisplayImGuiWindowLines( bool& open ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsSupported ) {
            return;
        }

        ImGui::SetNextWindowSize( ImVec2( 420.0f, 500.0f ), ImGuiCond_FirstUseEver );

        if ( ImGui::Begin( "Physics Debug Lines", &open ) ) {
            auto imageID{ imgui::ImGuiService::Get()->GetTextureID( mColorImageLines ) };
            ImGui::Image( imageID, ImVec2{ 1280, 720 } );

            ImGui::Spacing();
            ImGui::Separator();

            ImGui::Text( "FPS: %.1f", ImGui::GetIO().Framerate );
            ImGui::Text( "Frame Time: %.3f ms", 1000.0f / ImGui::GetIO().Framerate );

            ImGui::Spacing();
            ImGui::Separator();

            static core::f32 rotationSpeed{ 1.0f };
            static eastl::array<core::f32, 4> clearColor{ 0.10f, 0.10f, 0.12f, 1.0f };

            ImGui::SliderFloat( "Rotation Speed", &rotationSpeed, 0.0f, 10.0f );
            ImGui::ColorEdit4( "Clear Color", clearColor.data() );

            ImGui::Spacing();
            ImGui::Separator();
        }

        ImGui::End();
    }

    auto PhysicsDebugRendererSimple::Create( const PhysicsDebugRendererSimpleCreateInfo& spec ) -> eastl::unique_ptr<PhysicsDebugRendererSimple> {
        MKT_BEGIN_PROFILER();
        return eastl::make_unique<PhysicsDebugRendererSimple>( spec );
    }

    auto PhysicsDebugRendererSimple::GetLines() const -> const eastl::vector<DebugLine>& {
        MKT_BEGIN_PROFILER();
        return mLines;
    }

    auto PhysicsDebugRendererSimple::GetDroppedLineCount() const -> core::usize {
        MKT_BEGIN_PROFILER();
        return mDroppedLines;
    }
}
