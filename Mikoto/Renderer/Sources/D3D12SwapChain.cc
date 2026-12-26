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

#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Assert.hh>

#include <Platform/Window.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <directx/d3d12.h>
#include <directx/d3dx12.h>
#include <dxgi1_6.h>

#include <Renderer/Rhi/D3D12/D3D12Device.hh>
#include <Renderer/Rhi/D3D12/D3D12Texture.hh>
#include <Renderer/Rhi/D3D12/D3D12SwapChain.hh>
#include <Renderer/Rhi/D3D12/Direct3D12Helpers.hh>

namespace mikoto::renderer::d3d12 {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    SwapChain::SwapChain( const SwapChainDescription& description )
        : mDescription{ description } {
        mIsDestroyedAtOnce = true;

        if ( !mDescription.mWindow ) {
            MKT_THROW_INVALID_ARGUMENT( "A D3D12 swap chain needs a window." );
        }

        mDescription.mBackBufferCount = eastl::max( mDescription.mBackBufferCount, kMinBackBufferCount );
    }

    SwapChain::~SwapChain() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto SwapChain::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        auto* device{ core::checked_cast<Device*>( mDevice ) };
        auto* factory{ device->GetFactory() };

        if ( mDescription.mDimension.mWidth == 0 || mDescription.mDimension.mHeight == 0 ) {
            mDescription.mDimension = {
                .mWidth = core::as<core::u32>( mDescription.mWindow->GetWidth() ),
                .mHeight = core::as<core::u32>( mDescription.mWindow->GetHeight() )
            };
        }

        HWND window{};

        try {
            window = static_cast<HWND>( mDescription.mWindow->GetSystemHandle() );
        } catch ( const std::exception& exception ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The window has no native handle for D3D12: {}", exception.what() ) );
        }

        Microsoft::WRL::ComPtr<IDXGIFactory5> factory5{};
        BOOL allowTearing{ FALSE };

        if ( SUCCEEDED( factory->QueryInterface( IID_PPV_ARGS( &factory5 ) ) ) &&
             SUCCEEDED( factory5->CheckFeatureSupport( DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof( allowTearing ) ) ) ) {
            mAllowTearing = allowTearing == TRUE;
        }

        DXGI_SWAP_CHAIN_DESC1 description{};
        description.Width = mDescription.mDimension.mWidth;
        description.Height = mDescription.mDimension.mHeight;
        description.Format = d3d12::GetFormat( mDescription.mFormat );
        description.SampleDesc = { 1, 0 };
        description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        description.BufferCount = mDescription.mBackBufferCount;
        description.Scaling = DXGI_SCALING_STRETCH;
        description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        description.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
        description.Flags = mAllowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

        ID3D12CommandQueue* queue{ *core::checked_cast<Queue*>( device->GetQueue( QueueType::ePresent ) ) };
        Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain{};

        ThrowIfFailed( factory->CreateSwapChainForHwnd( queue, window, &description, nullptr, nullptr, &swapChain ) );
        ThrowIfFailed( swapChain.As( &mSwapChain ) );

        // Disable the Alt+Enter fullscreen toggle feature.
        // Switching to fullscreen will be handled manually.
        ThrowIfFailed( factory->MakeWindowAssociation( window, DXGI_MWA_NO_ALT_ENTER ) );

        CreateBackBuffers();
        mIsAllocated = true;
    }

    auto SwapChain::Destroy() -> void {
        MKT_BEGIN_PROFILER();

        // Presentation may still read an image.
        mDevice->WaitIdle();

        mImages.clear();
        mSwapChain.Reset();
        mIsAllocated = false;
    }

    auto SwapChain::CreateBackBuffers() -> void {
        MKT_BEGIN_PROFILER();
        auto* device{ core::checked_cast<Device*>( mDevice ) };

        for ( UINT index{}; index < mDescription.mBackBufferCount; ++index ) {
            Microsoft::WRL::ComPtr<ID3D12Resource> resource{};
            ThrowIfFailed( mSwapChain->GetBuffer( index, IID_PPV_ARGS( &resource ) ) );

            auto image{ device->CreateTexture( ExternalTextureDescription{
                .mWidth = mDescription.mDimension.mWidth,
                .mHeight = mDescription.mDimension.mHeight,
                .mFormat = mDescription.mFormat,
                .mTextureUsage = TextureUsageFlagsBits::RenderTarget | TextureUsageFlagsBits::CopyDest,
                .mImageResource = resource,
                .mIsSwapChainImage = true,
            } ) };

            if ( image.IsEmpty() ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot create the texture of a D3D12 back buffer." );
            }

            image->SetDebugName( string::Format( "SwapChain image {}", index ) );
            mImages.emplace_back( eastl::move( image ) );
        }

        mImageIndex = mSwapChain->GetCurrentBackBufferIndex();
    }

    auto SwapChain::AcquireNextImage() -> SwapChainStatus {
        MKT_BEGIN_PROFILER();
        const auto width{ mDescription.mWindow->GetWidth() };
        const auto height{ mDescription.mWindow->GetHeight() };

        if ( mDescription.mWindow->IsMinimized() || width <= 0 || height <= 0 ) {
            return SwapChainStatus::eUnavailable;
        }

        // DXGI stretches a stale size instead of reporting it.
        if ( core::as<core::u32>( width ) != mDescription.mDimension.mWidth || core::as<core::u32>( height ) != mDescription.mDimension.mHeight ) {
            return SwapChainStatus::eOutOfDate;
        }

        mImageIndex = mSwapChain->GetCurrentBackBufferIndex();
        return SwapChainStatus::eReady;
    }

    auto SwapChain::Present() -> SwapChainStatus {
        MKT_BEGIN_PROFILER();
        // https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-present
        constexpr UINT kEveryRefresh{ 1 };
        constexpr UINT kImmediately{ 0 };

        switch ( mDescription.mPresentMode ) {
            case PresentMode::eVSync:
            case PresentMode::eVSyncAdaptive:
                ThrowIfFailed( mSwapChain->Present( kEveryRefresh, 0 ) );
                break;
            case PresentMode::eLowLatency:
                ThrowIfFailed( mSwapChain->Present( kImmediately, 0 ) );
                break;
            case PresentMode::eTearing:
                ThrowIfFailed( mSwapChain->Present( kImmediately, mAllowTearing ? DXGI_PRESENT_ALLOW_TEARING : 0 ) );
                break;
        }

        return SwapChainStatus::eReady;
    }

    auto SwapChain::OnResize( const Extent2D& dimensions ) -> void {
        MKT_BEGIN_PROFILER();

        if ( dimensions.mWidth == 0 || dimensions.mHeight == 0 ) {
            return;
        }

        // ResizeBuffers requires every back-buffer reference to be released. WaitIdle drops the
        // ones finished recordings keep, and the caller holds none.
        // https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-resizebuffers#remarks
        mDevice->WaitIdle();
        mImages.clear();

        mDescription.mDimension = dimensions;
        ThrowIfFailed( mSwapChain->ResizeBuffers( mDescription.mBackBufferCount, dimensions.mWidth, dimensions.mHeight,
            d3d12::GetFormat( mDescription.mFormat ), mAllowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0 ) );

        CreateBackBuffers();
    }

    auto SwapChain::SetPresentMode( PresentMode presentMode ) -> void {
        mDescription.mPresentMode = presentMode;
    }

    auto SwapChain::GetExtent() const -> Extent2D {
        return mDescription.mDimension;
    }

    auto SwapChain::GetImageFormat() const -> Format {
        return mDescription.mFormat;
    }

    auto SwapChain::GetPresentMode() const -> PresentMode {
        return mDescription.mPresentMode;
    }

    auto SwapChain::GetBackBufferCount() const -> core::u32 {
        return core::as<core::u32>( mImages.size() );
    }

    auto SwapChain::GetCurrentBackBufferIndex() const -> core::u32 {
        return mImageIndex;
    }

    auto SwapChain::GetCurrentBackBuffer() const -> TextureHandle {
        return GetBackBuffer( mImageIndex );
    }

    auto SwapChain::GetBackBuffer( core::usize imageIndex ) const -> TextureHandle {
        MKT_ASSERT( imageIndex < mImages.size(), "Index out of bounds." );
        return mImages[imageIndex];
    }
}// namespace mikoto::renderer::d3d12

#endif
