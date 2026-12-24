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

#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Assert.hh>

#include <Platform/Window.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <Renderer/Rhi/D3D11/D3D11Device.hh>
#include <Renderer/Rhi/D3D11/D3D11Texture.hh>
#include <Renderer/Rhi/D3D11/D3D11SwapChain.hh>
#include <Renderer/Rhi/D3D11/Direct3D11Helpers.hh>

namespace mikoto::renderer::d3d11 {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    static auto CheckResult( HRESULT result, core::cstr operation ) -> void {
        if ( FAILED( result ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "D3D11 {} failed (HRESULT=0x{:08X}).", operation, core::as<core::u32>( result ) ) );
        }
    }

    SwapChain::SwapChain( const SwapChainDescription& description )
        : mDescription{ description } {
        if ( !mDescription.mWindow ) {
            MKT_THROW_INVALID_ARGUMENT( "A D3D11 swap chain needs a window." );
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
            MKT_THROW_RUNTIME_ERROR( string::Format( "The window has no native handle for D3D11: {}", exception.what() ) );
        }

        // The factory that made the device's adapter.
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice{};
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter{};
        Microsoft::WRL::ComPtr<IDXGIFactory2> factory{};
        CheckResult( device->GetDevice()->QueryInterface( IID_PPV_ARGS( &dxgiDevice ) ), "device query" );
        CheckResult( dxgiDevice->GetAdapter( &adapter ), "adapter query" );
        CheckResult( adapter->GetParent( IID_PPV_ARGS( &factory ) ), "factory query" );

        DXGI_SWAP_CHAIN_DESC1 description{};
        description.Width = mDescription.mDimension.mWidth;
        description.Height = mDescription.mDimension.mHeight;
        description.Format = d3d11::GetFormat( mDescription.mFormat );
        description.SampleDesc = { 1, 0 };
        description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        description.BufferCount = mDescription.mBackBufferCount;
        description.Scaling = DXGI_SCALING_STRETCH;
        description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

        DXGI_SWAP_CHAIN_FULLSCREEN_DESC fullscreen{};
        fullscreen.Windowed = TRUE;

        CheckResult( factory->CreateSwapChainForHwnd( device->GetDevice(), window, &description, &fullscreen, nullptr, &mSwapChain ), "swap chain creation" );

        CreateBackBuffer();
        mIsAllocated = true;
    }

    auto SwapChain::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        mImage.Reset();
        mSwapChain.Reset();
        mIsAllocated = false;
    }

    auto SwapChain::CreateBackBuffer() -> void {
        MKT_BEGIN_PROFILER();
        Microsoft::WRL::ComPtr<ID3D11Texture2D> buffer{};
        CheckResult( mSwapChain->GetBuffer( 0, IID_PPV_ARGS( &buffer ) ), "back buffer query" );

        TextureHandle image{ core::Ref<Texture>::New( TextureCreateDescription{}
            .SetWidth( mDescription.mDimension.mWidth )
            .SetHeight( mDescription.mDimension.mHeight )
            .SetFormat( mDescription.mFormat )
            .SetDimensions( TextureDimension::eTexture2D )
            .SetUsage( TextureUsageFlagsBits::RenderTarget | TextureUsageFlagsBits::CopyDest ), buffer ) };
        image->Initialize( mDevice );
        mImage = eastl::move( image );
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

        return SwapChainStatus::eReady;
    }

    auto SwapChain::Present() -> SwapChainStatus {
        MKT_BEGIN_PROFILER();
        // https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-present
        constexpr UINT kEveryRefresh{ 1 };
        constexpr UINT kImmediately{ 0 };

        const bool synchronized{ mDescription.mPresentMode == PresentMode::eVSync || mDescription.mPresentMode == PresentMode::eVSyncAdaptive };
        CheckResult( mSwapChain->Present( synchronized ? kEveryRefresh : kImmediately, 0 ), "presentation" );

        return SwapChainStatus::eReady;
    }

    auto SwapChain::OnResize( const Extent2D& dimensions ) -> void {
        MKT_BEGIN_PROFILER();

        if ( dimensions.mWidth == 0 || dimensions.mHeight == 0 ) {
            return;
        }

        // ResizeBuffers needs every reference to the back buffer gone, bindings included. WaitIdle
        // drops the ones finished recordings keep, and the caller holds none.
        mDevice->WaitIdle();
        auto* context{ core::checked_cast<Device*>( mDevice )->GetDeviceContext() };
        mImage.Reset();
        context->ClearState();
        context->Flush();

        mDescription.mDimension = dimensions;
        CheckResult( mSwapChain->ResizeBuffers( mDescription.mBackBufferCount, dimensions.mWidth, dimensions.mHeight,
            d3d11::GetFormat( mDescription.mFormat ), 0 ), "swap chain resize" );

        CreateBackBuffer();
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
        return 1;
    }

    auto SwapChain::GetCurrentBackBufferIndex() const -> core::u32 {
        return 0;
    }

    auto SwapChain::GetCurrentBackBuffer() const -> TextureHandle {
        return mImage;
    }

    auto SwapChain::GetBackBuffer( core::usize imageIndex ) const -> TextureHandle {
        MKT_ASSERT( imageIndex == 0, "D3D11 exposes one back buffer." );
        return mImage;
    }
}// namespace mikoto::renderer::d3d11

#endif
