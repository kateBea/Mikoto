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

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Platform/Window.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/OpenGL/OpenGLHelpers.hh>
#include <Renderer/Rhi/OpenGL/OpenGLTexture.hh>
#include <Renderer/Rhi/OpenGL/OpenGLSwapChain.hh>

namespace mikoto::renderer::opengl {

    using namespace mikoto::renderer::rhi;

    SwapChain::SwapChain( const SwapChainDescription &desc )
        : mContext{ desc.mWindow ? desc.mWindow->GetOpenGLContext() : nullptr }, mDesc{ desc } {
        if ( !mContext ) {
            MKT_THROW_INVALID_ARGUMENT( "An OpenGL swap chain needs a window with an OpenGL context." );
        }
    }

    SwapChain::~SwapChain() {
        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto SwapChain::Initialize() -> void {
        MakeCurrent();
        glCreateFramebuffers( 1, &mFramebuffer );

        if ( mDesc.mDimension.mWidth == 0 || mDesc.mDimension.mHeight == 0 ) {
            mDesc.mDimension = {
                .mWidth = core::as<core::u32>( mDesc.mWindow->GetWidth() ),
                .mHeight = core::as<core::u32>( mDesc.mWindow->GetHeight() )
            };
        }

        OnResize( mDesc.mDimension );
        SetPresentMode( mDesc.mPresentMode );
        mIsAllocated = true;
    }

    auto SwapChain::Destroy() -> void {
        MakeCurrent();
        glDeleteFramebuffers( 1, &mFramebuffer );

        mFramebuffer = 0;
        mImage.Reset();
        mIsAllocated = false;
    }

    auto SwapChain::MakeCurrent() -> void {
        if ( !mContext->MakeCurrent() ) {
            MKT_THROW_RUNTIME_ERROR( "The window backend could not make the OpenGL context current." );
        }
    }

    auto SwapChain::AcquireNextImage() -> SwapChainStatus {
        const auto width{ mDesc.mWindow->GetWidth() };
        const auto height{ mDesc.mWindow->GetHeight() };

        if ( mDesc.mWindow->IsMinimized() || width <= 0 || height <= 0 ) {
            return SwapChainStatus::eUnavailable;
        }

        if ( core::as<core::u32>( width ) != mDesc.mDimension.mWidth || core::as<core::u32>( height ) != mDesc.mDimension.mHeight ) {
            return SwapChainStatus::eOutOfDate;
        }

        return SwapChainStatus::eReady;
    }

    auto SwapChain::Present() -> SwapChainStatus {
        MKT_BEGIN_PROFILER();
        MakeCurrent();

        const auto &image{ dynamic_cast<const Texture &>( *mImage ) };
        const auto width{ core::as<GLint>( mDesc.mDimension.mWidth ) };
        const auto height{ core::as<GLint>( mDesc.mDimension.mHeight ) };

        glNamedFramebufferTexture( mFramebuffer, GL_COLOR_ATTACHMENT0, image.Name(), 0 );
        glNamedFramebufferReadBuffer( mFramebuffer, GL_COLOR_ATTACHMENT0 );
        glBindFramebuffer( GL_DRAW_FRAMEBUFFER, 0 );
        glDrawBuffer( GL_BACK );
        glDisable( GL_SCISSOR_TEST );
        glDisable( GL_FRAMEBUFFER_SRGB );
        // The window's first row is at the bottom, the picture's at the top.
        glBlitNamedFramebuffer( mFramebuffer, 0, 0, 0, width, height, 0, height, width, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST );
        CheckError( "presentation blit" );

        if ( !mContext->SwapBuffers() ) {
            MKT_THROW_RUNTIME_ERROR( "The window backend could not swap OpenGL buffers." );
        }

        return SwapChainStatus::eReady;
    }

    auto SwapChain::OnResize( const Extent2D &dimensions ) -> void {
        if ( !dimensions.mWidth || !dimensions.mHeight ) {
            return;
        }

        mDesc.mDimension = dimensions;
        mImage = mDevice->CreateTexture( TextureCreateDescription{}
            .SetName( mDesc.mName )
            .SetWidth( dimensions.mWidth )
            .SetHeight( dimensions.mHeight )
            .SetFormat( mDesc.mFormat )
            .SetDimensions( TextureDimension::eTexture2D )
            .SetUsage( TextureUsageFlagsBits::RenderTarget | TextureUsageFlagsBits::CopySource | TextureUsageFlagsBits::CopyDest |
                           TextureUsageFlagsBits::ShaderResource ) );
    }

    auto SwapChain::SetPresentMode( PresentMode mode ) -> void {
        // GLX/WGL_EXT_swap_control_tear: negative is "at once when late".
        constexpr core::i32 kAdaptive{ -1 };
        constexpr core::i32 kEveryRefresh{ 1 };
        constexpr core::i32 kImmediately{ 0 };

        mDesc.mPresentMode = mode;
        MakeCurrent();

        bool accepted{};

        switch ( mode ) {
            case PresentMode::eVSyncAdaptive:
                accepted = mContext->SetSwapInterval( kAdaptive ) || mContext->SetSwapInterval( kEveryRefresh );
                break;
            case PresentMode::eVSync:
                accepted = mContext->SetSwapInterval( kEveryRefresh );
                break;
            case PresentMode::eLowLatency:
            case PresentMode::eTearing:
                accepted = mContext->SetSwapInterval( kImmediately );
                break;
        }

        if ( !accepted ) {
            MKT_CORE_LOGGER_WARN( "The window backend could not set the OpenGL swap interval." );
        }
    }

    auto SwapChain::GetExtent() const -> Extent2D {
        return mDesc.mDimension;
    }

    auto SwapChain::GetImageFormat() const -> Format {
        return mDesc.mFormat;
    }

    auto SwapChain::GetPresentMode() const -> PresentMode {
        return mDesc.mPresentMode;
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

    auto SwapChain::GetBackBuffer( core::usize index ) const -> TextureHandle {
        if ( index ) {
            MKT_THROW_OUT_OF_RANGE( "OpenGL exposes one offscreen presentation image." );
        }

        return mImage;
    }
}// namespace mikoto::renderer::opengl
