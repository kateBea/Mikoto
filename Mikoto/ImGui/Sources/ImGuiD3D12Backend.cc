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

#include <ranges>

#include <EASTL/array.h>

// ImGuizmo requires ImGui declarations before its header.
#include <imgui.h>
#include <ImGuizmo.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <Assets/Utility.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Core/RenderSystem.hh>

#include <ImGui/ImGuiD3D12Backend.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <imgui_impl_dx12.h>
#include <imgui_impl_sdl3.h>

#include <Renderer/Rhi/D3D12/D3D12Device.hh>
#include <Renderer/Rhi/D3D12/D3D12Context.hh>
#include <Renderer/Rhi/D3D12/Direct3D12Helpers.hh>

namespace mikoto::imgui {

    using namespace mikoto::core;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    auto ExampleDescriptorHeapAllocator::Create( ID3D12Device* device, ID3D12DescriptorHeap* heap ) -> void {
        MKT_BEGIN_PROFILER();
        IM_ASSERT( mHeap == nullptr && mFreeIndices.empty() );
        mHeap = heap;
        D3D12_DESCRIPTOR_HEAP_DESC desc = heap->GetDesc();
        mHeapType = desc.Type;
        mHeapStartCpu = mHeap->GetCPUDescriptorHandleForHeapStart();
        mHeapStartGpu = mHeap->GetGPUDescriptorHandleForHeapStart();
        mHeapHandleIncrement = device->GetDescriptorHandleIncrementSize( mHeapType );
        mFreeIndices.reserve( ( int )desc.NumDescriptors );

        for ( int n = desc.NumDescriptors; n > 0; n-- ) {
            mFreeIndices.push_back( n - 1 );
        }
    }

    auto ExampleDescriptorHeapAllocator::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        mHeap = nullptr;
        mFreeIndices.clear();
    }

    auto ExampleDescriptorHeapAllocator::Alloc( D3D12_CPU_DESCRIPTOR_HANDLE* outCpuDescHandle, D3D12_GPU_DESCRIPTOR_HANDLE* outGpuDescHandle ) -> void {
        MKT_BEGIN_PROFILER();
        IM_ASSERT( mFreeIndices.Size > 0 );
        int idx = mFreeIndices.back();
        mFreeIndices.pop_back();
        outCpuDescHandle->ptr = mHeapStartCpu.ptr + ( idx * mHeapHandleIncrement );
        outGpuDescHandle->ptr = mHeapStartGpu.ptr + ( idx * mHeapHandleIncrement );
    }

    auto ExampleDescriptorHeapAllocator::Free( D3D12_CPU_DESCRIPTOR_HANDLE outCpuDescHandle, D3D12_GPU_DESCRIPTOR_HANDLE outGpuDescHandle ) -> void {
        MKT_BEGIN_PROFILER();
        int cpu_idx = ( int )( ( outCpuDescHandle.ptr - mHeapStartCpu.ptr ) / mHeapHandleIncrement );
        int gpu_idx = ( int )( ( outGpuDescHandle.ptr - mHeapStartGpu.ptr ) / mHeapHandleIncrement );
        IM_ASSERT( cpu_idx == gpu_idx );
        mFreeIndices.push_back( cpu_idx );
    }

    ImGuiD3D12Backend::ImGuiD3D12Backend( const ImGuiBackendCreateInfo& createInfo )
        : ImGuiBackend{ createInfo } {
        MKT_BEGIN_PROFILER();
        auto dimensions{ renderer::rhi::InferDimensions( mResolution ) };

        mDimensions.Width = dimensions.first;
        mDimensions.Height = dimensions.second;
        mDimensions.DepthOrArraySize = 1;
    }

    auto ImGuiD3D12Backend::Init() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        InitImages();

        mCommandList = mDevice->CreateCommandList( renderer::rhi::QueueType::eGraphics );
        mCommandList->SetDebugName( "ImGui Command Buffer" );

        mDeviceResources = core::checked_cast<renderer::d3d12::Device*>( mDevice )->GetHeapResources();

        InitImGuiForD3D12();
        mIsInitialized = true;
    }

    auto ImGuiD3D12Backend::Shutdown() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mIsInitialized ) {
            return;
        }

        mDevice->WaitIdle();

        // Handles need to be disabled as the destruction of the graphics context
        // is deferred to the ImGuiService destruction where we might not have a context ready
        // Services in Mikoto do not do their cleanup in the destructor they do it on the Shutdown method
        mColorImage.Reset();
        mDepthImage.Reset();

        for ( const auto item: mTextureIdMap | std::views::values ) {
            mSrvDescHeapAlloc.Free( item.mCpuHandle, item.mGpuHandle );
        }

        ImGui_ImplDX12_Shutdown();
        ImGui_ImplSDL3_Shutdown();

        mCommandList.Reset();

        mIsInitialized = false;
    }

    auto ImGuiD3D12Backend::BeginFrame() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        ImGui_ImplDX12_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        ImGuizmo::BeginFrame();
    }

    auto ImGuiD3D12Backend::EndFrame() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        renderer::d3d12::Context* context{ core::checked_cast<renderer::d3d12::Context*>( renderer::RenderSystem::Get()->GetContext() ) };

        // If the swap chain has been resized, we need to recreate the framebuffers and images
        renderer::d3d12::D3D12SwapChainHandle swapChain{ context->GetSwapChain() };

        if ( swapChain->GetWidth() != mDimensions.Width || swapChain->GetHeight() != mDimensions.Height ) {
            mDimensions.Width = swapChain->GetWidth();
            mDimensions.Height = swapChain->GetHeight();

            // Might not be optimal, but ensures the device is idle before recreating resources.
            // This blocks this thread until the GPU is idle, which can cause a performance,
            // But resizing should not be happening often
            mDevice->WaitIdle();

            InitImages();
        }

#if false
        ImGui::Begin("Performance");

        const float fps = ImGui::GetIO().Framerate;
        const float frameTime = 1000.0f / fps;

        ImGui::Text("FPS: %.1f", fps);
        ImGui::Text("Frame time: %.2f ms", frameTime);

        ImGui::End();
#endif

        ImGui::Render();

        mCommandList->Open( { .mScopeName = "ImGui Render" } );

        RecordCommands();

        mCommandList->Close();

        auto submitInfo{ renderer::rhi::SubmitInfo{}
            .AddCommandList( mCommandList ) };
        renderer::RenderSystem::Get()->BatchSubmission( eastl::move( submitInfo ), renderer::rhi::QueueType::eGraphics );

#if false
        renderer::RenderSystem::Get()->SetPresentTarget( ImGuiService::Get()->GetFinalComposition() );
#endif

        if ( const ImGuiIO & io{ ImGui::GetIO() }; io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable ) {
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
        }
    }

    auto ImGuiD3D12Backend::GetFinalComposition() -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        return mColorImage;
    }

    auto ImGuiD3D12Backend::ConstructImGuiTextureID( const renderer::rhi::ITexture* texture ) -> ImTextureID {
        MKT_BEGIN_PROFILER();

        if ( !texture ) {
            return 0;
        }

        std::lock_guard lock{ mImTextureAllocMutex };
        const renderer::d3d12::Texture* pTexture{ core::checked_cast<const renderer::d3d12::Texture*>( texture ) };

        if ( !mTextureIdMap.contains( texture ) ) {

            auto& imTextureInfo{ mTextureIdMap[texture] = ImTextureInfo{} };

            mSrvDescHeapAlloc.Alloc( &imTextureInfo.mCpuHandle, &imTextureInfo.mGpuHandle );
            pTexture->CreateSrv( imTextureInfo.mCpuHandle.ptr, renderer::rhi::kAllSubResources, texture->GetFormat(), texture->GetDimension() );

            // Pre shader model 6.6 path, now all descriptors are allocated from one global heap
            //ID3D12Device2* device{ core::checked_cast<d3d12::Device*>( mDevice )->GetDevice() };
            //mDeviceResources->mShaderResourceViewHeap->CopyToShaderVisibleHeap(index);
        }

        return ( ImTextureID )mTextureIdMap[texture].mGpuHandle.ptr;
    }

    auto ImGuiD3D12Backend::ConstructImGuiTextureID( renderer::rhi::TextureHandle texture ) -> ImTextureID {
        MKT_BEGIN_PROFILER();
        return ConstructImGuiTextureID( texture.GetPtr() );
    }

    auto ImGuiD3D12Backend::InitImages() -> void {
        MKT_BEGIN_PROFILER();
        // Color Device attachment. Since we will manage these textures here we can set
        // the tracking state to manual so we will handle the transitions and barriers ourselves
        auto colorDesc{ renderer::rhi::TextureCreateDescription{}
            .SetWidth( core::as<core::i32>( mDimensions.Width ) )
            .SetHeight( core::as<core::i32>( mDimensions.Height ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::CopySource | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource )// I will copy from this guy to swapchain image
            .SetFormat( renderer::rhi::Format::eBGRA8_UNORM ) };

        mColorImage = mDevice->CreateTexture( colorDesc );
        mColorImage->SetDebugName( "ImGui Color image" );

        // Depth attachment
        auto depthDesc{ renderer::rhi::TextureCreateDescription{}
            .SetWidth( core::as<core::i32>( mDimensions.Width ) )
            .SetHeight( core::as<core::i32>( mDimensions.Height ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::DepthTarget )
            .SetFormat( renderer::rhi::Format::eD32 ) };

        mDepthImage = mDevice->CreateTexture( depthDesc );
        mDepthImage->SetDebugName( "ImGui Depth image" );
    }

    auto ImGuiD3D12Backend::InitImGuiForD3D12() -> void {
        MKT_BEGIN_PROFILER();

        renderer::d3d12::Device* device{ core::checked_cast<renderer::d3d12::Device*>( mDevice ) };
        renderer::d3d12::Context* context{ core::checked_cast<renderer::d3d12::Context*>( renderer::RenderSystem::Get()->GetContext() ) };

        renderer::d3d12::Queue* queue{ core::checked_cast<renderer::d3d12::Queue*>( device->GetQueue( renderer::rhi::QueueType::eGraphics ) ) };
        ID3D12CommandQueue* cmdQueue{ *queue };

        ImGui_ImplDX12_InitInfo initInfo{};
        initInfo.Device = device->GetDevice();
        initInfo.CommandQueue = cmdQueue;
        initInfo.NumFramesInFlight = context->GetBackBufferCount();
        initInfo.RTVFormat = renderer::d3d12::GetFormat( mColorImage->GetFormat() );
        initInfo.DSVFormat = renderer::d3d12::GetFormat( mDepthImage->GetFormat() );

        static constexpr core::u32 kSrvHeapSize{ 4096u };

        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors = kSrvHeapSize;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        renderer::d3d12::ThrowIfFailed( device->GetDevice()->CreateDescriptorHeap( &desc, IID_PPV_ARGS( &mSrvDescHeap ) ) );
        mSrvDescHeapAlloc.Create( device->GetDevice(), mSrvDescHeap.Get() );

        mSrvDescHeap->SetName( L"Imgui SRV Heap" );

        // Allocating SRV descriptors (for textures) is up to the application, so we provide callbacks.
        // (current version of the backend will only allocate one descriptor, future versions will need to allocate more)
        initInfo.SrvDescriptorHeap = mSrvDescHeap.Get();

        initInfo.SrvDescriptorAllocFn =
            []( ImGui_ImplDX12_InitInfo*,
                D3D12_CPU_DESCRIPTOR_HANDLE* outCpuHandle,
                D3D12_GPU_DESCRIPTOR_HANDLE* outGpuHandle ) {
            return mSrvDescHeapAlloc.Alloc( outCpuHandle, outGpuHandle );
        };
        initInfo.SrvDescriptorFreeFn =
            []( ImGui_ImplDX12_InitInfo*,
                D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle,
                D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle ) {
            return mSrvDescHeapAlloc.Free( cpuHandle, gpuHandle );
        };

        if ( !ImGui_ImplSDL3_InitForD3D( GetSDLWindow() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Failed to initialize ImGui SDL for Direct3D." );
        }

        if ( !ImGui_ImplDX12_Init( &initInfo ) ) {
            ImGui_ImplSDL3_Shutdown();
            MKT_THROW_RUNTIME_ERROR( "ImGuiD3D12Backend - Failed to initialize D3D12 for ImGui" );
        }
    }

    auto ImGuiD3D12Backend::RecordCommands() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        renderer::d3d12::CommandList* cmd{ core::checked_cast<renderer::d3d12::CommandList*>( mCommandList.GetPtr() ) };
        ID3D12GraphicsCommandList* d3d12CmdList{ *cmd };

        auto graphicsState{ renderer::rhi::RenderPassDescription{}
            .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( mDimensions.Width ), core::as<core::i32>( mDimensions.Height ) } )
            .AddDepthTarget( mDepthImage )
            .AddRenderTarget( mColorImage, renderer::rhi::kColorMagenta ) };

        // Both targets are cleared, so discard their previous contents while
        // waiting for any earlier recording that used the same storage.
        mCommandList->SetBarrier( renderer::rhi::BarrierDescription{}
            .AddTexture( renderer::rhi::TextureBarrierDescription{}
                .SetTexture( mColorImage.GetPtr() )
                .SetBeforeStage( renderer::rhi::PipelineStageFlagsBits::AllCommands )
                .SetBeforeAccess( renderer::rhi::BarrierAccessFlagsBits::None )
                .SetBeforeLayout( renderer::rhi::TextureLayoutBits::Unknown )
                .SetAfterStage( renderer::rhi::PipelineStageFlagsBits::RenderTarget )
                .SetAfterAccess( renderer::rhi::BarrierAccessFlagsBits::ColorAttachmentWrite )
                .SetAfterLayout( renderer::rhi::TextureLayoutBits::RenderTarget ) )
            .AddTexture( renderer::rhi::TextureBarrierDescription{}
                .SetTexture( mDepthImage.GetPtr() )
                .SetBeforeStage( renderer::rhi::PipelineStageFlagsBits::AllCommands )
                .SetBeforeAccess( renderer::rhi::BarrierAccessFlagsBits::None )
                .SetBeforeLayout( renderer::rhi::TextureLayoutBits::Unknown )
                .SetAfterStage( renderer::rhi::PipelineStageFlagsBits::EarlyFragmentTests | 
                    renderer::rhi::PipelineStageFlagsBits::LateFragmentTests )
                .SetAfterAccess( renderer::rhi::BarrierAccessFlagsBits::DepthStencilWrite )
                .SetAfterLayout( renderer::rhi::TextureLayoutBits::DepthStencil ) ) );

        mCommandList->BeginRenderPass( graphicsState );
        mCommandList->SetClearColor( mColorImage.GetPtr(), mClearColor );

        // ComPtr::operator&() is for output parameters and can release the existing pointer.
        // Use Get() when passing an existing COM object to an API.
        ID3D12DescriptorHeap* descriptorHeap{ mSrvDescHeap.Get() };
        d3d12CmdList->SetDescriptorHeaps( 1, &descriptorHeap );

        ImGui_ImplDX12_RenderDrawData( ImGui::GetDrawData(), d3d12CmdList );

        mCommandList->EndRenderPass();

        mCommandList->SetBarrier( renderer::rhi::BarrierDescription{}.AddTexture(
            renderer::rhi::TextureBarrierDescription{}
                .SetTexture( mColorImage.GetPtr() )
                .SetBeforeStage( renderer::rhi::PipelineStageFlagsBits::RenderTarget )
                .SetBeforeAccess( renderer::rhi::BarrierAccessFlagsBits::ColorAttachmentWrite )
                .SetBeforeLayout( renderer::rhi::TextureLayoutBits::RenderTarget )
                .SetAfterStage( renderer::rhi::PipelineStageFlagsBits::AllCommands )
                .SetAfterAccess( renderer::rhi::BarrierAccessFlagsBits::ShaderSampledRead )
                .SetAfterLayout( renderer::rhi::TextureLayoutBits::ShaderResource ) ) );

    }
}// namespace mikoto::gui

#endif
