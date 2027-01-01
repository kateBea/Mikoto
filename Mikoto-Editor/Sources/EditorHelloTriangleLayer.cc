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

#include <Rhi/Utility.hh>

#include <Core/Core.hh>
#include <Engine/Layer.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/TimeService.hh>
#include <Text/LocalizationService.hh>

#include <Platform/Event.hh>
#include <Platform/CoreEvents.hh>

#include <Assets/Image.hh>
#include <Assets/Utility.hh>

#include <Graphics/Core/RenderSystem.hh>

#include <Rhi/GpuDevice.hh>
#include <Rhi/Types.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>

#include <Layers/EditorHelloTriangleLayer.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::asset;
    using namespace mikoto::scene;
    using namespace mikoto::graphics;
    using namespace mikoto::rhi;
    using namespace mikoto::filesystem;

    EditorHelloTriangleLayer::EditorHelloTriangleLayer( platform::IWindow *window )
        : mName{ "EditorHelloTriangleLayer" }, mWindow{ window } {
        MKT_BEGIN_PROFILER();
        mDevice = graphics::RenderSystem::Get()->GetGpuDevice();
    }

    auto EditorHelloTriangleLayer::OnCreate() -> void {
        MKT_BEGIN_PROFILER();
        // Create color attachment
        auto colorDesc{ rhi::TextureCreateDescription{}
            .SetWidth( core::as<core::i32>( 1920 ) )
            .SetHeight( core::as<core::i32>( 1080 ) )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetMultisampling( rhi::Multisampling::eMsaaX1 )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( rhi::Format::eBGRA8_UNORM ) };
        mColorImage = mDevice->CreateTexture( colorDesc );
        mColorImage->SetDebugName( "HelloTriangleLayer Color image" );

        // Create depth attachment
        auto depthDesc{ rhi::TextureCreateDescription{}
            .SetWidth( core::as<core::i32>( 1920 ) )
            .SetHeight( core::as<core::i32>( 1080 ) )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetMultisampling( rhi::Multisampling::eMsaaX1 )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget )
            .SetFormat( rhi::Format::eD32 ) };
        mDepthImage = mDevice->CreateTexture( depthDesc );
        mDepthImage->SetDebugName( "HelloTriangleLayer Depth image" );

        // Create shaders
        mVertexShader = graphics::RenderSystem::Get().GetShaderLibrary()->LoadShader( "HelloWorld_Vert.slang", rhi::ShaderType::eVertex );

        mPixelShader = graphics::RenderSystem::Get().GetShaderLibrary()->LoadShader( "HelloWorld_Frag.slang", rhi::ShaderType::ePixel );

        // Create pipeline

        auto graphicsPipelineDescription{ rhi::GraphicsPipelineDescription{}
            .AddShader( mPixelShader )
            .AddShader( mVertexShader )

            .SetDepthFormat( rhi::Format::eD32 )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )


            .SetPolygonMode( rhi::PolygonMode::eFill )
            .SetWindingOrder( rhi::WindingOrder::eCounterClockwise )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList ) };
        mPipeline = mDevice->CreatePipeline( graphicsPipelineDescription );
        mPipeline->SetDebugName( "HelloTriangleLayer Pipeline" );

        // Create the command list
        mCommandList = mDevice->CreateCommandList( rhi::QueueType::eGraphics );
        mCommandList->SetDebugName( "HelloTriangleLayer CommandList" );
    }

    auto EditorHelloTriangleLayer::OnDestroy() -> void {
        MKT_BEGIN_PROFILER();
        mDevice->WaitIdle();

        mPipeline.Reset();

        mVertexShader.Reset();
        mPixelShader.Reset();

        mColorImage.Reset();
        mDepthImage.Reset();

        mCommandList.Reset();
    }

    auto EditorHelloTriangleLayer::OnUpdate( float timeStep ) -> void {
        MKT_BEGIN_PROFILER();
        mCommandList->Open( { .mScopeName = "EditorHelloTriangleLayer Render" } );

        // Set graphics state
        auto graphicsState{ rhi::RenderPassDescription{}
            .SetRenderArea( rhi::Rect{ 1920, 1080 } )
            .AddDepthTarget( mDepthImage )
            .AddRenderTarget( mColorImage, rhi::Color{ 1.0f, 0.2f, 0.4f, 1.0f } ) };
        // Both targets are cleared, so discard their previous contents while
        // waiting for any earlier recording that used the same storage.
        mCommandList->SetBarrier( rhi::BarrierDescription{}
            .AddTexture( rhi::TextureBarrierDescription{}
                .SetTexture( mColorImage.GetPtr() )
                .SetBeforeStage( rhi::PipelineStageFlagsBits::AllCommands )
                .SetBeforeAccess( rhi::BarrierAccessFlagsBits::None )
                .SetBeforeLayout( rhi::TextureLayoutBits::Unknown )
                .SetAfterStage( rhi::PipelineStageFlagsBits::RenderTarget )
                .SetAfterAccess( rhi::BarrierAccessFlagsBits::ColorAttachmentWrite )
                .SetAfterLayout( rhi::TextureLayoutBits::RenderTarget ) )
            .AddTexture( rhi::TextureBarrierDescription{}
                .SetTexture( mDepthImage.GetPtr() )
                .SetBeforeStage( rhi::PipelineStageFlagsBits::AllCommands )
                .SetBeforeAccess( rhi::BarrierAccessFlagsBits::None )
                .SetBeforeLayout( rhi::TextureLayoutBits::Unknown )
                .SetAfterStage( rhi::PipelineStageFlagsBits::EarlyFragmentTests | rhi::PipelineStageFlagsBits::LateFragmentTests )
                .SetAfterAccess( rhi::BarrierAccessFlagsBits::DepthStencilWrite )
                .SetAfterLayout( rhi::TextureLayoutBits::DepthStencil ) ) );
        mCommandList->BeginRenderPass( graphicsState );

        mCommandList->BindPipeline( mPipeline.GetPtr() );

        mCommandList->SetViewportState( rhi::ViewportState{}
            .AddViewportAndScissorRect( Viewport( 1920, 1080 ) ) );

        constexpr auto drawArguments{ rhi::DrawArguments{}
            .SetInstanceCount( 1 )
            .SetVertexCount( 3 ) };
        mCommandList->Draw( drawArguments );

        mCommandList->EndRenderPass();

        mCommandList->SetBarrier( rhi::BarrierDescription{}
            .AddTexture( rhi::GetTextureBarrier(
                mColorImage.GetPtr(),
                mCommandList->GetTextureUsage( mColorImage.GetPtr() ).value_or(
                    rhi::ResourceUsage{
                        .mStages = rhi::PipelineStageFlagsBits::AllCommands,
                        .mAccess = rhi::BarrierAccessFlagsBits::MemoryRead | rhi::BarrierAccessFlagsBits::MemoryWrite,
                        .mLayout = rhi::TextureLayoutBits::ShaderResource,
                    } ),
                rhi::ResourceUsage{
                    .mStages = rhi::PipelineStageFlagsBits::AllCommands,
                    .mAccess = rhi::BarrierAccessFlagsBits::ShaderSampledRead,
                    .mLayout = rhi::TextureLayoutBits::ShaderResource,
                } ) ) );

        mCommandList->Close();

        auto submitInfo{ rhi::SubmitInfo{}
            .AddCommandList( mCommandList ) };
        graphics::RenderSystem::Get()->BatchSubmission( eastl::move( submitInfo ), rhi::QueueType::eGraphics );

        if ( mIsImguiWindowActive ) {
            DisplayImGuiWindow();
        }
    }

    auto EditorHelloTriangleLayer::OnRender( float ) -> void {
    }

    auto EditorHelloTriangleLayer::GetName() const -> eastl::string_view {
        return mName;
    }

    auto EditorHelloTriangleLayer::OnEvent( platform::Event &event ) -> void {
        MKT_BEGIN_PROFILER();

        if ( event.IsType( platform::EventType::KEY_PRESSED_EVENT ) ) {
            if ( const auto *keyPressed{ dynamic_cast<platform::KeyPressedEvent *>( MKT_ADDRESSOF( event ) ) } ) {
                if ( keyPressed->GetKeyCode() == platform::KeyCode::Key_H ) {
                    mIsImguiWindowActive = !mIsImguiWindowActive;
                }
            }
        }
    }

    auto EditorHelloTriangleLayer::DisplayImGuiWindow() -> void {
        MKT_BEGIN_PROFILER();
        ImGui::SetNextWindowSize( ImVec2( 420.0f, 500.0f ), ImGuiCond_FirstUseEver );

        if ( imgui::BeginWindow( imgui::widget::LocalizedLabel( "editor_hello_triangle_layer_hello_triangle_tests", "Hello Triangle Tests" ).c_str(), &mIsImguiWindowActive ) ) {
            auto imageID{ imgui::ImGuiService::Get()->GetTextureID( mColorImage ) };
            ImGui::Image( imageID, ImVec2{ 1280, 720 } );

            ImGui::Spacing();
            ImGui::Separator();

            ImGui::Text( "FPS: %.1f", ImGui::GetIO().Framerate );
            ImGui::Text( MKT_LOC( "editor_hello_triangle_layer_frame_time_ms" ).c_str(), 1000.0f / ImGui::GetIO().Framerate );

            ImGui::Spacing();
            ImGui::Separator();

            static core::f32 rotationSpeed{ 1.0f };
            static eastl::array<core::f32, 4> clearColor{ 0.10f, 0.10f, 0.12f, 1.0f };

            ImGui::SliderFloat( imgui::widget::LocalizedLabel( "editor_hello_triangle_layer_rotation_speed", "Rotation Speed" ).c_str(), &rotationSpeed, 0.0f, 10.0f );
            ImGui::ColorEdit4( imgui::widget::LocalizedLabel( "editor_hello_triangle_layer_clear_color", "Clear Color" ).c_str(), clearColor.data() );

            ImGui::Spacing();
            ImGui::Separator();

            ImGui::TextDisabled( MKT_LOC( "editor_hello_triangle_layer_press_h_to_hide_show_this_window" ).c_str() );
        }

        ImGui::End();
    }
}
