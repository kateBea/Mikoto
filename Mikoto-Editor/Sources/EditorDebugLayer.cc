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

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <Math/Math.hh>

#include <Memory/Allocator.hh>

#include <Filesystem/File.hh>
#include <Filesystem/Path.hh>
#include <Filesystem/FileService.hh>

#include <Platform/Event.hh>
#include <Platform/KeyCodes.hh>
#include <Platform/CoreEvents.hh>
#include <Platform/InputSystem.hh>

#include <Assets/Utility.hh>
#include <Assets/Importer.hh>
#include <Assets/AssetModel.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/AssetRegistryService.hh>
#include <Assets/TextureUploader.hh>

#include <Graphics/Core/RenderSystem.hh>

#include <Rhi/Buffer.hh>
#include <Rhi/GpuDevice.hh>
#include <Rhi/Texture.hh>
#include <Rhi/Types.hh>

#include <Scene/SceneCamera.hh>

#include <Layers/EditorDebugLayer.hh>

#include <Application/EditorPaths.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::asset;
    using namespace mikoto::scene;
    using namespace mikoto::graphics;
    using namespace mikoto::rhi;
    using namespace mikoto::filesystem;

    EditorDebugLayer::EditorDebugLayer( platform::IWindow* window )
        : mName{ "GameLayer" }, mWindow{ window } {
        MKT_BEGIN_PROFILER();
        mDevice = graphics::RenderSystem::Get()->GetGpuDevice();
    }

    auto EditorDebugLayer::OnUpdate( float deltaTime ) -> void {
        MKT_BEGIN_PROFILER();
        // D3D11 does not implement bindless yet
        if ( mDevice->IsGraphicsApi( rhi::GraphicsAPI::eD3D11 ) ) {
            return;
        }

        UpdateCameraState( deltaTime );

        mCommandList->Open( { .mScopeName = "EditorDebug Render" } );

        // Fill the constant buffer
        mCameraProps.mView = glm::lookAt(
            glm::vec3{ 0.0f, 0.0f, -50.0f },// camera position
            glm::vec3{ 0.0f, 0.0f, 0.0f },  // target (sphere center)
            glm::vec3{ 0.0f, 1.0f, 0.0f }   // up direction
        );

        const core::f32 aspectRatio{ 1920.0f / 1080.0f };
        mCameraProps.mProjection = glm::perspective(
            glm::radians( 60.0f ),// FOV
            aspectRatio,          // width / height
            0.1f,                 // near plane
            100.0f                // far plane
        );

        // Renders to the whole render area and spikes GPU usage
        // mCameraProps.mView = mEditorCamera->GetViewMatrix();
        // mCameraProps.mProjection = mEditorCamera->GetProjection();

        mCommandList->Write( mConstantBuffer.GetPtr(), MKT_ADDRESSOF( mCameraProps ), MKT_SIZEOF( mCameraProps ) );

        // Set graphics state
        auto graphicsState{ rhi::RenderPassDescription{}
            .SetRenderArea( rhi::Rect{ 1920, 1080 } )
            .AddDepthTarget( mDepthImage )
            .AddRenderTarget( mColorImage, rhi::Color{ 1.0f, 0.2f, 0.4f, 1.0f } ) };

        // Resource barriers must be recorded before dynamic rendering begins.
        if ( mMeshes.empty() ) {
            UploadMeshes();
        }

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

        auto bindingDescription{ rhi::BindResourcesDescription{}
            .SetBindPoint( rhi::PipelineType::eGraphics )
            .SetPipelineLayout( mPipelineLayoutHandle.GetPtr() )
            .AddResourceSet( 0, mBindingSetHandle.GetPtr() )
            .AddResourceSet( 1, mDescriptorTable.GetPtr() ) };
        mCommandList->BindPipelineResources( bindingDescription );

        for ( auto& mesh: mMeshes ) {
            mCommandList->BindIndexBuffer( mesh.mIndices.GetPtr() );
            mCommandList->BindVertexBuffer( rhi::VertexBufferBinding{}
                .SetBufferBinding( 0 )
                .SetBuffer( mesh.mVertices.GetPtr() )
                .SetElementStride( MKT_SIZEOF( asset::VertexDescription_Std430Alignment ) ) );

            mCommandList->SetViewportState( rhi::ViewportState{}
                .AddViewportAndScissorRect( Viewport( 1920, 1080 ) ) );

            // Issue draw call
            const auto drawArguments{ rhi::DrawArguments{}
                .SetInstanceCount( 1000 )
                .SetIndexCount( mesh.mIndexCount )
                .SetVertexCount( mesh.mVertexCount ) };
            mCommandList->DrawIndexed( drawArguments );
        }

        mCommandList->EndRenderPass();
        mCommandList->SetBarrier( rhi::BarrierDescription{}.AddTexture(
            rhi::TextureBarrierDescription{}
                .SetTexture( mColorImage.GetPtr() )
                .SetBeforeStage( rhi::PipelineStageFlagsBits::RenderTarget )
                .SetBeforeAccess( rhi::BarrierAccessFlagsBits::ColorAttachmentWrite )
                .SetBeforeLayout( rhi::TextureLayoutBits::RenderTarget )
                .SetAfterStage( rhi::PipelineStageFlagsBits::AllCommands )
                .SetAfterAccess( rhi::BarrierAccessFlagsBits::ShaderSampledRead )
                .SetAfterLayout( rhi::TextureLayoutBits::ShaderResource ) ) );

        mCommandList->Close();

        auto submitInfo{ rhi::SubmitInfo{}
            .AddCommandList( mCommandList ) };
        graphics::RenderSystem::Get()->BatchSubmission( eastl::move( submitInfo ), rhi::QueueType::eGraphics );
    }

    auto EditorDebugLayer::OnCreate() -> void {
        MKT_BEGIN_PROFILER();
        // D3D11 does not implement bindless yet
        if ( mDevice->IsGraphicsApi( rhi::GraphicsAPI::eD3D11 ) ) {
            return;
        }

        // Create color attachment
        auto colorDesc{ rhi::TextureCreateDescription{}
            .SetWidth( core::as<core::i32>( 1920 ) )
            .SetHeight( core::as<core::i32>( 1080 ) )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetMultisampling( rhi::Multisampling::eMsaaX1 )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( rhi::Format::eBGRA8_UNORM ) };

        mColorImage = mDevice->CreateTexture( colorDesc );
        mColorImage->SetDebugName( "GameLayer Color image" );

        // Create depth attachment
        auto depthDesc{ rhi::TextureCreateDescription{}
            .SetWidth( core::as<core::i32>( 1920 ) )
            .SetHeight( core::as<core::i32>( 1080 ) )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetMultisampling( rhi::Multisampling::eMsaaX1 )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget )
            .SetFormat( rhi::Format::eD32 ) };

        mDepthImage = mDevice->CreateTexture( depthDesc );
        mDepthImage->SetDebugName( "GameLayer Depth image" );

        // Create shaders
        mVertexShader = graphics::RenderSystem::Get().GetShaderLibrary()->LoadShader( "HelloTriangle_Vert.slang", rhi::ShaderType::eVertex );
        mVertexShader->DumpShaderCode();

        mPixelShader = graphics::RenderSystem::Get().GetShaderLibrary()->LoadShader( "HelloTriangle_Frag.slang", rhi::ShaderType::ePixel );
        mPixelShader->DumpShaderCode();

        // Create pipeline
        eastl::array bindings{
            rhi::VertexBindingDescription{}
                .SetBinding( 0 )
                .SetStride( sizeof( asset::VertexDescription_Std430Alignment ) )
                .SetInputRate( rhi::InputRate::ePerVertex )
        };

        eastl::array attributes{
            rhi::VertexAttributeDescription{}
                .SetName( "POSITION" )
                .SetLocation( 0 )
                .SetBinding( 0 )
                .SetFormat( rhi::Format::eRGB32_FLOAT )
                .SetOffset( offsetof( asset::VertexDescription_Std430Alignment, mPosition ) ),

            rhi::VertexAttributeDescription{}
                .SetName( "TEXCOORD" )
                .SetLocation( 1 )
                .SetBinding( 0 )
                .SetFormat( rhi::Format::eRG32_FLOAT )
                .SetOffset( offsetof( asset::VertexDescription_Std430Alignment, mUv0 ) )
        };

        mVertexInputLayout = mDevice->CreateInputLayout( rhi::InputLayoutCreateDescription{}
            .SetBindings( bindings )
            .SetAttributes( attributes )
            .SetShader( mVertexShader ) );

        // Optional. Get the bindings ready to pass in the resources to the GPU
        asset::ImageHandle image{ asset::ProcessImage2D( "Resources/Textures/texture.png" ) };
        mSimpleTexture = asset::CreateImageTexture( *mDevice, *image, "Simple texture" );

        auto constantBufferDesc{ rhi::BufferCreateDescription{}
            .SetCpuAccessType( rhi::AccessType::eWrite )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Constant | rhi::BufferUsageFlagsBits::CopyDest )
            .SetResourceType( rhi::ResourceType::eConstantBuffer )
            .SetByteSize( MKT_SIZEOF( ConstantBuffer ) ) };
        mConstantBuffer = mDevice->CreateBuffer( constantBufferDesc );

        auto samplerDes{ rhi::SamplerCreateDescription{}
            .SetFilter( rhi::SamplerFilter::eNearest )
            .SetWrap( rhi::SamplerWrapMode::eRepeat )
            .SetBorderColor( rhi::kColorWhite ) };
        mSamplerState = mDevice->CreateSampler( samplerDes );

        // Create the command list
        mCommandList = mDevice->CreateCommandList( rhi::QueueType::eGraphics );
        mCommandList->SetDebugName( "GameLayer CommandList" );

        // We will upload a texture and a buffer to do some effects, see Triangle_Frag
        // Ideally we want to automate this process by allowing each backend to be able to use shader reflection
        auto layoutDesc{ rhi::BindingLayoutDescription{}
            .SetRegisterSpace( 0 )
            .SetShaderVisibility( rhi::ShaderFlagsBits::All )
            .AddItem( rhi::BindingLayoutItem::Sampler( 0 ) )
            .AddItem( rhi::BindingLayoutItem::TextureSRV( 1 ) )
            .AddItem( rhi::BindingLayoutItem::ConstantBuffer( 2 ) ) };
        mBindingLayoutHandle = mDevice->CreateBindingLayout( layoutDesc );

        // Bindless setup
        auto bindlessLayout{ rhi::DescriptorTableLayoutDescription{}
            .SetVisibility( rhi::ShaderFlagsBits::All )
            .SetRegisterSpace( 1 )
            .AddBindlessItem( rhi::BindlessLayoutItem::TextureSRV( 0, 1024 ) )
            .AddBindlessItem( rhi::BindlessLayoutItem::Samplers( 1, 1024 ) ) };
        mBindlessLayout = mDevice->CreateDescriptorTableLayout( bindlessLayout );

        // A pipeline layout describes what kind of group of resources we can bind
        // To a specific bind point. We can bind resources for Compute pipelines or Graphics pipelines, etc
        // This is handy if we have too many pipelines that share same layout for group of resources
        // we can just bind the resources once for all subsequent draws as long as the pipelines use same layout.
        mPipelineLayoutHandle = mDevice->CreatePipelineLayout( rhi::PipelineLayoutCreateDescription{}
            .AddBindingLayout( mBindingLayoutHandle )
            .AddBindingLayout( mBindlessLayout ) );

        auto graphicsPipelineDescription{ rhi::GraphicsPipelineDescription{}
            .AddShader( mPixelShader )
            .AddShader( mVertexShader )
            .SetInputLayout( mVertexInputLayout )

            .SetDepthFormat( rhi::Format::eD32 )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )


            .SetPolygonMode( rhi::PolygonMode::eFill )
            .SetCullMode( rhi::CullMode::eCullBack )
            .SetWindingOrder( rhi::WindingOrder::eCounterClockwise )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetPipelineLayout( mPipelineLayoutHandle ) };
        mPipeline = mDevice->CreatePipeline( graphicsPipelineDescription );

        mDescriptorTable = mDevice->CreateDescriptorTable( mBindlessLayout );

        auto bindingSetDesc{ rhi::BindingTableDescription{}
            .AddItem( rhi::BindingTableItem::Sampler( 0, mSamplerState.GetPtr() ) )
            .AddItem( rhi::BindingTableItem::TextureSRV( 1, mSimpleTexture.GetPtr() ) )
            .AddItem( rhi::BindingTableItem::ConstantBuffer( 2, mConstantBuffer.GetPtr() ) ) };
        mBindingSetHandle = mDevice->CreateBindingTable( bindingSetDesc, mBindingLayoutHandle );

        ( void )mDevice->WriteDescriptorTable( mDescriptorTable, rhi::BindingTableItem::Sampler( 0, mSamplerState.GetPtr() ) );
        ( void )mDevice->WriteDescriptorTable( mDescriptorTable, rhi::BindingTableItem::TextureSRV( 1, mSimpleTexture.GetPtr() ) );

        scene::SceneCameraDescription cameraDescription{
            .mFov = 45.0,
            .mAspectRatio = core::as<float>( mWindow->GetWidth() ) / core::as<float>( mWindow->GetHeight() ),
            .mNearPlane = 0.1f,
            .mFarPlane = 3000.0f,
            .mWindow = mWindow
        };

        mEditorCamera = core::Ref<scene::SceneCamera>::New( cameraDescription );

        for ( const auto* model: { "deadpool/scene.gltf", "miss_galaxy/scene.gltf", "bee/scene.gltf" } ) {
            asset::AssetRegistryService::Get()->Load<asset::Model>( asset::AssetRef<asset::Model>{ filesystem::Path{ GetEditorPaths().mPrefabs / model } } );
        }

        mModelHandle = asset::AssetRegistryService::Get()->LoadNow<asset::Model>( "Resources/Shapes/cone/scene.gltf" ).Get();
    }

    auto EditorDebugLayer::UploadMeshes() -> void {
        MKT_BEGIN_PROFILER();

        const auto upload{ [this]( const void* data, const core::usize bytes, const BufferUsageFlags usage, const BarrierAccessFlags access ) {
            auto description{ BufferCreateDescription{}
                .SetBufferUsage( usage | BufferUsageFlagsBits::CopyDest )
                .SetHeapType( HeapType::eDeviceLocal )
                .SetFormat( Format::eR32_UINT ) };
            description.mElementSize = bytes;

            auto buffer{ mDevice->CreateBuffer( description ) };
            mCommandList->Write( buffer.GetPtr(), data, bytes );
            mCommandList->SetBarrier( BarrierDescription{}.AddBuffer( BufferBarrierDescription{}
                .SetBuffer( buffer.GetPtr() )
                .SetBeforeStage( PipelineStageFlagsBits::Copy )
                .SetBeforeAccess( BarrierAccessFlagsBits::TransferWrite )
                .SetAfterStage( PipelineStageFlagsBits::VertexInput )
                .SetAfterAccess( access ) ) );
            return buffer;
        } };

        for ( core::u32 index{}; index < mModelHandle->GetMeshNodeCount(); ++index ) {
            const auto& data{ mModelHandle->GetMeshNode( index ).GetRenderData() };

            if ( !data ) {
                continue;
            }

            const auto vertices{ data->GetVertices() };
            const auto indices{ data->GetIndices() };

            mMeshes.push_back( MeshBuffers{
                .mVertices = upload( vertices.data(), vertices.size() * sizeof( vertices.front() ), BufferUsageFlagsBits::Vertex, BarrierAccessFlagsBits::VertexAttributeRead ),
                .mIndices = upload( indices.data(), indices.size_bytes(), BufferUsageFlagsBits::Index, BarrierAccessFlagsBits::IndexRead ),
                .mVertexCount = data->GetVertexCount(),
                .mIndexCount = core::as<core::u32>( indices.size() ),
            } );
        }
    }

    auto EditorDebugLayer::UpdateCameraState( float ts ) -> void {
        MKT_BEGIN_PROFILER();

        mEditorCamera->SetMovementSpeed( 30 );
        mEditorCamera->SetRotationSpeed( 30 );

        mEditorCamera->SetFarPlane( 0.01 );
        mEditorCamera->SetNearPlane( 2000 );

        mEditorCamera->WantRotation( true, true );

        mEditorCamera->SetFieldOfView( 45 );

        // Set viewport to the currently active window we can either expand
        // the final composition to occupy the whole screen or just an ImGui viewport
        mEditorCamera->SetViewportSize( mWindow->GetWidth(), mWindow->GetHeight() );

        if ( platform::InputSystem::Get()->IsMouseKeyPressed( platform::Mouse_Button_Right ) ) {
            mEditorCamera->EnableCamera( true );
            mEditorCamera->Dolly( platform::InputSystem::Get()->GetMouseScrollDelta().second );
        }
        else {
            mEditorCamera->EnableCamera( false );
        }

        mEditorCamera->Update( ts );
    }

    auto EditorDebugLayer::OnDestroy() -> void {
        MKT_BEGIN_PROFILER();
        // Ensure GPU is done
        mDevice->WaitIdle();

        mPipeline.Reset();
        mPipelineLayoutHandle.Reset();
        mBindingLayoutHandle.Reset();
        mVertexInputLayout.Reset();

        mBindlessLayout.Reset();
        mDescriptorTable.Reset();

        mVertexShader.Reset();
        mPixelShader.Reset();

        mConstantBuffer.Reset();

        mSimpleTexture.Reset();
        mColorImage.Reset();
        mDepthImage.Reset();

        mSamplerState.Reset();

        mBindingSetHandle.Reset();

        mMeshes.clear();
        mModelHandle.Reset();

        mCommandList.Reset();
    }

    auto EditorDebugLayer::OnRender( float ) -> void {
    }

    auto EditorDebugLayer::GetName() const -> eastl::string_view {
        return mName;
    }

    auto EditorDebugLayer::OnEvent( platform::Event& event ) -> void {
        MKT_BEGIN_PROFILER();

        if ( event.IsType( platform::EventType::MOUSE_BUTTON_PRESSED_EVENT ) ) {
            auto* mouseButtonEvent{
                core::as<platform::MouseButtonPressedEvent*>( MKT_ADDRESSOF( event ) )
            };

            if ( mouseButtonEvent->GetMouseButton() == platform::Mouse_Button_Right ) {
                const float angularSpeed{ 15.0f };

                // Example: rotate around Y (local)
                mRotation.y += angularSpeed;
                mCameraProps.mModel = math::RecomputeTransform( mPosition, mScale, mRotation, mPivot );
            }
        }
    }
}// namespace mikoto::editor
