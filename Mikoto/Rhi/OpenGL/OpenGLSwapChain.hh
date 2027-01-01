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

#ifndef MIKOTO_RHI_OPEN_GL_OPEN_GL_SWAP_CHAIN_HH
#define MIKOTO_RHI_OPEN_GL_OPEN_GL_SWAP_CHAIN_HH

#include <Rhi/SwapChain.hh>

namespace mikoto::platform {
    class IOpenGLWindowContext;
}

namespace mikoto::rhi::opengl {

    // GL has no window images to draw to through the RHI. This is one offscreen image of the
    // window's size; Present copies it to the window's framebuffer and swaps.
    class SwapChain final : public rhi::ISwapChain {
    public:
        explicit SwapChain( const rhi::SwapChainDescription &desc );

        MKT_NODISCARD auto AcquireNextImage() -> rhi::SwapChainStatus override;
        MKT_NODISCARD auto Present() -> rhi::SwapChainStatus override;

        auto SetPresentMode( rhi::PresentMode mode ) -> void override;
        auto OnResize( const rhi::Extent2D &dimensions ) -> void override;

        MKT_NODISCARD auto GetExtent() const -> rhi::Extent2D override;
        MKT_NODISCARD auto GetBackBufferCount() const -> core::u32 override;
        MKT_NODISCARD auto GetImageFormat() const -> rhi::Format override;
        MKT_NODISCARD auto GetPresentMode() const -> rhi::PresentMode override;
        MKT_NODISCARD auto GetCurrentBackBufferIndex() const -> core::u32 override;
        MKT_NODISCARD auto GetCurrentBackBuffer() const -> rhi::TextureHandle override;
        MKT_NODISCARD auto GetBackBuffer( core::usize index ) const -> rhi::TextureHandle override;

        ~SwapChain() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto MakeCurrent() -> void;

    private:
        core::u32 mFramebuffer{};
        platform::IOpenGLWindowContext *mContext{};

        rhi::TextureHandle mImage{};
        rhi::SwapChainDescription mDesc{};
    };
}// namespace mikoto::rhi::opengl

#endif// MIKOTO_RHI_OPEN_GL_OPEN_GL_SWAP_CHAIN_HH
